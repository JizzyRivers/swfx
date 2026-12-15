// SPDX-License-Identifier: GPL-3.0-only
// gameswf render_handler on Direct3D 8 (original Xbox) and Direct3D 9 (Windows): pre-transformed triangles, one batch per state,
// Flash layer masks on the stencil buffer. Same drawing rules as the PC renderer in pc/swfplay.cpp.
#include "../player/gfx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/image.h"
#include "gameswf/gameswf.h"
#include "gameswf/gameswf_types.h"

using namespace gameswf;

#define FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR | D3DFVF_TEX1)
struct vertex { float x, y, z, rhw; DWORD diffuse, specular; float u, v; };

static gfx_device* s_dev;
static swfx_renderer_stats s_stats;
static bool s_cursor_hidden;

#define BATCH 6144	// vertices; 32 B each, well inside the push buffer
static vertex s_v[BATCH];
static int s_n;
static gfx_texture* s_bound;
static bool s_bound_clamp;

static void flush()
{
	if (!s_n) return;
	s_dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, s_n / 3, s_v, sizeof(vertex));
	s_stats.triangles += s_n / 3;
	s_stats.draws++;
	s_n = 0;
}

static void bind(gfx_texture* tex, bool clamp)
{
	if (tex == s_bound && clamp == s_bound_clamp) return;
	flush();
	s_bound = tex;
	s_bound_clamp = clamp;
	s_dev->SetTexture(0, tex);
	s_dev->SetTextureStageState(0, D3DTSS_COLOROP, tex ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
	s_dev->SetTextureStageState(0, D3DTSS_ALPHAOP, tex ? D3DTOP_MODULATE : D3DTOP_SELECTARG2);
	GFX_ADDRESS(s_dev, clamp ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP);
}

static void push(float x, float y, DWORD diffuse, DWORD specular, float u, float v)
{
	vertex& q = s_v[s_n++];
	q.x = x - 0.5f; q.y = y - 0.5f; q.z = 0; q.rhw = 1;
	q.diffuse = diffuse; q.specular = specular; q.u = u; q.v = v;
}

static void room(int vertices) { if (s_n + vertices > BATCH) flush(); }

// ---------------------------------------------------------------- textures
struct xbox_bitmap : public bitmap_info
{
	gfx_texture* tex;
	int w, h;	// size in the movie's own pixels; the texture is that resampled to powers of two
	int kb;
	xbox_bitmap() : tex(0), w(0), h(0), kb(0) {}
	~xbox_bitmap() { if (tex) { if (s_bound == tex) bind(0, false); tex->Release(); s_stats.texture_kb -= kb; } }
	int get_width() const { return w; }
	int get_height() const { return h; }
};

static int pot_capped(int v)
{
	int p = 1;
	while (p < v) p <<= 1;
#ifdef _XBOX
	if (p > v && p > 8 && v < p * 3 / 4) p >>= 1;	// a little over a power of two: shrink rather than double
#endif
	return p > GFX_MAX_TEXTURE ? GFX_MAX_TEXTURE : p;
}

static xbox_bitmap* make_bitmap(const Uint8* data, int w, int h, int pitch, int bpp)
{
	xbox_bitmap* b = new xbox_bitmap;
	b->w = w;
	b->h = h;
	if (w <= 0 || h <= 0 || !data) return b;
	int tw = pot_capped(w), th = pot_capped(h);
	#ifdef _XBOX
	HRESULT hr = s_dev->CreateTexture(tw, th, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &b->tex);
#else
	HRESULT hr = s_dev->CreateTexture(tw, th, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &b->tex, NULL);
#endif
	if (FAILED(hr))
	{
		swfx_log("[gfx] out of texture memory at %dx%d (%d KB in use)", tw, th, s_stats.texture_kb);
		b->tex = 0;
		return b;
	}
	DWORD* linear = (DWORD*) malloc((size_t) tw * th * 4);
	if (!linear) return b;
	for (int y = 0; y < th; y++)
	{
		int sy = (int) (((y + 0.5f) * h) / th);
		for (int x = 0; x < tw; x++)
		{
			int sx = (int) (((x + 0.5f) * w) / tw);
			const Uint8* s = data + sy * pitch + sx * bpp;
			DWORD c;
			if (bpp == 1) c = ((DWORD) s[0] << 24) | 0xFFFFFF;
			else c = ((DWORD) (bpp == 4 ? s[3] : 255) << 24) | ((DWORD) s[0] << 16) | ((DWORD) s[1] << 8) | s[2];
			linear[y * tw + x] = c;
		}
	}
	D3DLOCKED_RECT lr;
	b->tex->LockRect(0, &lr, NULL, 0);
#ifdef _XBOX
	XGSwizzleRect(linear, 0, NULL, lr.pBits, tw, th, NULL, 4);
#else
	for (int y = 0; y < th; y++) memcpy((char*) lr.pBits + y * lr.Pitch, linear + y * tw, tw * 4);
#endif
	b->tex->UnlockRect(0);
	free(linear);
	b->kb = tw * th * 4 / 1024;
	s_stats.texture_kb += b->kb;
	return b;
}

// ---------------------------------------------------------------- renderer
static int clamp255(float v) { return v < 0 ? 0 : v > 255 ? 255 : (int) v; }
static DWORD argb(const rgba& c) { return D3DCOLOR_ARGB(c.m_a, c.m_r, c.m_g, c.m_b); }

struct xbox_renderer : public gameswf::render_handler
{
	matrix mat;
	cxform cx;
	float sx, sy, ox, oy;	// movie twips -> screen pixels
	struct style { int mode; DWORD diffuse, specular; xbox_bitmap* bm; matrix m; bool clamp; } fill;
	bool line_on;
	DWORD line_color;
	float line_width;
	int mask_level;
	bool submitting;
	float bx0, by0, bx1, by1;	// the stage on screen

	xbox_renderer() : sx(1), sy(1), ox(0), oy(0), line_on(false), line_color(0), line_width(0), mask_level(0), submitting(false), blend(0)
	{
		fill.mode = 0;
		fill.bm = 0;
	}

	bitmap_info* create_bitmap_info_empty() { return new xbox_bitmap; }
	bitmap_info* create_bitmap_info_alpha(int w, int h, unsigned char* data) { return make_bitmap(data, w, h, w, 1); }
	bitmap_info* create_bitmap_info_rgb(image::rgb* im) { return make_bitmap(im->m_data, im->m_width, im->m_height, im->m_pitch, 3); }
	bitmap_info* create_bitmap_info_rgba(image::rgba* im) { return make_bitmap(im->m_data, im->m_width, im->m_height, im->m_pitch, 4); }
	video_handler* create_video_handler() { return 0; }

	void stencil_test()
	{
		s_dev->SetRenderState(D3DRS_STENCILENABLE, mask_level > 0);
		s_dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_LESSEQUAL);	// draw where stencil >= level
		s_dev->SetRenderState(D3DRS_STENCILREF, mask_level);
		s_dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
		s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALL);
	}

	void begin_display(rgba bg, int vx, int vy, int vw, int vh, float x0, float x1, float y0, float y1)
	{
		sx = vw / (x1 - x0);
		sy = vh / (y1 - y0);
		ox = vx - x0 * sx;
		oy = vy - y0 * sy;
		bx0 = (float) vx; by0 = (float) vy; bx1 = (float) (vx + vw); by1 = (float) (vy + vh);
		gfx_viewport view = { (DWORD) vx, (DWORD) vy, (DWORD) vw, (DWORD) vh, 0.0f, 1.0f };
		s_dev->SetViewport(&view);

		s_dev->SetRenderState(D3DRS_ZENABLE, FALSE);
		s_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
		s_dev->SetRenderState(D3DRS_LIGHTING, FALSE);
		s_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
		s_dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
		s_dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
		s_dev->SetRenderState(D3DRS_SPECULARENABLE, TRUE);
		s_dev->SetRenderState(D3DRS_STENCILMASK, 0xFF);
		s_dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0xFF);
		s_dev->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
		s_dev->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
		s_dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
		s_dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
		s_dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
		s_dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
		GFX_FILTER(s_dev, D3DTEXF_LINEAR);
		s_dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
		s_dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		GFX_SET_FVF(s_dev, FVF);
		mask_level = 0;
		submitting = false;
		blend = -1;
		set_blend_mode(0);
		stencil_test();
		s_dev->SetTexture(0, 0);
		s_bound = (gfx_texture*) 1;	// force the next bind to set the stage
		bind(0, false);
		s_stats.triangles = s_stats.draws = 0;
		quad(ox + x0 * sx, oy + y0 * sy, ox + x1 * sx, oy + y1 * sy, argb(bg) | 0xFF000000);
	}

	void quad(float ax, float ay, float bx, float by, DWORD c)
	{
		room(6);
		push(ax, ay, c, 0, 0, 0); push(bx, ay, c, 0, 0, 0); push(ax, by, c, 0, 0, 0);
		push(bx, ay, c, 0, 0, 0); push(bx, by, c, 0, 0, 0); push(ax, by, c, 0, 0, 0);
	}

	void end_display()
	{
		flush();
		bind(0, false);
		mask_level = 0;
		stencil_test();
	}
	void set_matrix(const matrix& m) { mat = m; }
	void set_cxform(const cxform& c) { cx = c; }
	void fill_style_disable(int side) { if (side == 0) fill.mode = 0; }
	void fill_style_color(int side, const rgba& c)
	{
		if (side != 0) return;
		fill.mode = 1;
		fill.diffuse = argb(cx.transform(c));
		fill.specular = 0;
	}
	void set_texture_colors(const cxform& c)
	{
		fill.diffuse = D3DCOLOR_ARGB(clamp255(c.m_[3][0] * 255 + c.m_[3][1]), clamp255(c.m_[0][0] * 255),
			clamp255(c.m_[1][0] * 255), clamp255(c.m_[2][0] * 255));
		fill.specular = D3DCOLOR_ARGB(0, clamp255(c.m_[0][1]), clamp255(c.m_[1][1]), clamp255(c.m_[2][1]));
	}
	void fill_style_bitmap(int side, bitmap_info* bi, const matrix& m, gameswf::render_handler::bitmap_wrap_mode wm, gameswf::render_handler::bitmap_blend_mode)
	{
		if (side != 0) return;
		fill.mode = 2;
		fill.bm = static_cast<xbox_bitmap*>(bi);
		fill.m = m;
		fill.clamp = wm == gameswf::render_handler::WRAP_CLAMP;
		set_texture_colors(cx);
	}
	void line_style_disable() { line_on = false; }
	void line_style_color(rgba c) { line_on = true; line_color = argb(cx.transform(c)); }
	void line_style_width(float w) { line_width = w; }
	void set_antialiased(bool) {}
	bool test_stencil_buffer(const rect&, Uint8) { return false; }

	// Fixed-function versions of the blend modes, applied per shape. Stage 1 multiplies colour by alpha
	// where the blend factors can't do it. Darken, difference, overlay and hard light need a separate
	// layer and are drawn as normal.
	int blend;
	void set_blend_mode(Uint8 mode)
	{
		if (mode == 1) mode = 0;
		if (mode == blend) return;
		flush();
		blend = mode;
		DWORD src = D3DBLEND_SRCALPHA, dst = D3DBLEND_INVSRCALPHA, op = D3DBLENDOP_ADD;
		bool premultiply = false;
		switch (mode)
		{
		case 3: src = D3DBLEND_DESTCOLOR; premultiply = true; break;	// multiply
		case 4: src = D3DBLEND_ONE; dst = D3DBLEND_INVSRCCOLOR; premultiply = true; break;	// screen
		case 5: src = D3DBLEND_ONE; dst = D3DBLEND_ONE; op = D3DBLENDOP_MAX; premultiply = true; break;	// lighten
		case 8: dst = D3DBLEND_ONE; break;	// add
		case 9: dst = D3DBLEND_ONE; op = D3DBLENDOP_REVSUBTRACT; break;	// subtract
		}
		s_dev->SetRenderState(D3DRS_SRCBLEND, src);
		s_dev->SetRenderState(D3DRS_DESTBLEND, dst);
		s_dev->SetRenderState(D3DRS_BLENDOP, op);
		if (premultiply)
		{
			s_dev->SetTextureStageState(1, D3DTSS_COLORARG1, D3DTA_CURRENT);
			s_dev->SetTextureStageState(1, D3DTSS_COLORARG2, D3DTA_CURRENT | D3DTA_ALPHAREPLICATE);
			s_dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_MODULATE);
			s_dev->SetTextureStageState(1, D3DTSS_ALPHAARG1, D3DTA_CURRENT);
			s_dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
		}
		else
		{
			s_dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
			s_dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
		}
	}

	void begin_submit_mask()
	{
		flush();
		submitting = true;
		s_dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
		s_dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
		s_dev->SetRenderState(D3DRS_STENCILREF, mask_level);
		s_dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_INCR);
		s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
	}
	void end_submit_mask()
	{
		flush();
		submitting = false;
		mask_level++;
		stencil_test();
	}
	void disable_mask()
	{
		flush();
		if (mask_level > 0) mask_level--;
		// pull every pixel above the new level back down to it
		bind(0, false);
		s_dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
		s_dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_LESS);
		s_dev->SetRenderState(D3DRS_STENCILREF, mask_level);
		s_dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
		s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
		quad(bx0, by0, bx1, by1, 0xFF000000);
		flush();
		stencil_test();
	}
	bool is_visible(const rect&) { return true; }
	void set_cursor(gameswf::render_handler::cursor_type c) { s_cursor_hidden = c == gameswf::render_handler::INVISIBLE_CURSOR; }
	void open() {}

	void mesh(const void* coords, int n, int step)
	{
		const Sint16* c = (const Sint16*) coords;
		if (!fill.mode && !submitting) return;
		if (fill.mode == 2 && !fill.bm->tex) return;
		bool textured = fill.mode == 2;
		bind(textured ? fill.bm->tex : 0, textured && fill.clamp);

		float a = mat.m_[0][0] * sx, b = mat.m_[0][1] * sx, tx = mat.m_[0][2] * sx + ox;
		float d = mat.m_[1][0] * sy, e = mat.m_[1][1] * sy, ty = mat.m_[1][2] * sy + oy;
		float ua = 0, ub = 0, uc = 0, va = 0, vb = 0, vc = 0;
		if (textured)
		{
			float iw = 1.0f / fill.bm->w, ih = 1.0f / fill.bm->h;
			ua = fill.m.m_[0][0] * iw; ub = fill.m.m_[0][1] * iw; uc = fill.m.m_[0][2] * iw;
			va = fill.m.m_[1][0] * ih; vb = fill.m.m_[1][1] * ih; vc = fill.m.m_[1][2] * ih;
		}
		DWORD diffuse = fill.diffuse, specular = fill.specular;
		for (int i = 0; i + 2 < n; i += step)
		{
			const Sint16* p = c + i * 2;
			// strips are stitched together with repeated points: skip the empty triangles
			if ((p[0] == p[2] && p[1] == p[3]) || (p[2] == p[4] && p[3] == p[5])) continue;
			room(3);
			for (int k = 0; k < 3; k++)
			{
				float x = p[k * 2], y = p[k * 2 + 1];
				push(a * x + b * y + tx, d * x + e * y + ty, diffuse, specular,
					ua * x + ub * y + uc, va * x + vb * y + vc);
			}
		}
	}
	void draw_mesh_strip(const void* coords, int n) { mesh(coords, n, 1); }
	void draw_triangle_list(const void* coords, int n) { mesh(coords, n, 3); }

	void draw_line_strip(const void* coords, int n)
	{
		if (!line_on) return;
		bind(0, false);
		const Sint16* c = (const Sint16*) coords;
		float hw = line_width * sx * mat.get_max_scale() * 0.5f;
		if (hw < 0.5f) hw = 0.5f;
		for (int i = 0; i + 1 < n; i++)
		{
			point p, a, b;
			p = point(c[i * 2], c[i * 2 + 1]); mat.transform(&a, p);
			p = point(c[i * 2 + 2], c[i * 2 + 3]); mat.transform(&b, p);
			a = point(a.m_x * sx + ox, a.m_y * sy + oy);
			b = point(b.m_x * sx + ox, b.m_y * sy + oy);
			float dx = b.m_x - a.m_x, dy = b.m_y - a.m_y, len = sqrtf(dx * dx + dy * dy);
			if (len == 0) continue;
			float nx = -dy / len * hw, ny = dx / len * hw;
			room(6);
			push(a.m_x + nx, a.m_y + ny, line_color, 0, 0, 0); push(b.m_x + nx, b.m_y + ny, line_color, 0, 0, 0); push(a.m_x - nx, a.m_y - ny, line_color, 0, 0, 0);
			push(b.m_x + nx, b.m_y + ny, line_color, 0, 0, 0); push(b.m_x - nx, b.m_y - ny, line_color, 0, 0, 0); push(a.m_x - nx, a.m_y - ny, line_color, 0, 0, 0);
		}
	}

	void draw_bitmap(const matrix& m, bitmap_info* bi, const rect& r, const rect& uv, rgba color)
	{
		xbox_bitmap* bm = static_cast<xbox_bitmap*>(bi);
		if (!bm->tex) return;
		bind(bm->tex, true);
		point in[4] = { point(r.m_x_min, r.m_y_min), point(r.m_x_max, r.m_y_min), point(r.m_x_min, r.m_y_max), point(r.m_x_max, r.m_y_max) };
		point t[4] = { point(uv.m_x_min, uv.m_y_min), point(uv.m_x_max, uv.m_y_min), point(uv.m_x_min, uv.m_y_max), point(uv.m_x_max, uv.m_y_max) };
		point p[4];
		for (int k = 0; k < 4; k++)
		{
			point q;
			m.transform(&q, in[k]);
			p[k] = point(q.m_x * sx + ox, q.m_y * sy + oy);
		}
		static const int order[6] = { 0, 1, 2, 1, 3, 2 };
		DWORD c = argb(color);
		room(6);
		for (int k = 0; k < 6; k++) push(p[order[k]].m_x, p[order[k]].m_y, c, 0, t[order[k]].m_x, t[order[k]].m_y);
	}
};

gameswf::render_handler* swfx_create_renderer(gfx_device* dev)
{
	s_dev = dev;
	return new xbox_renderer;
}

swfx_renderer_stats swfx_get_stats() { return s_stats; }
bool swfx_cursor_hidden() { return s_cursor_hidden; }

// ---------------------------------------------------------------- the host's own screens
void swfx_ui_begin(int x, int y, int w, int h)
{
	gfx_viewport view = { (DWORD) x, (DWORD) y, (DWORD) w, (DWORD) h, 0.0f, 1.0f };
	s_dev->SetViewport(&view);
	s_dev->SetRenderState(D3DRS_ZENABLE, FALSE);
	s_dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
	s_dev->SetRenderState(D3DRS_LIGHTING, FALSE);
	s_dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
	s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALL);
	s_dev->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
	s_dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
	s_dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	s_dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
	s_dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
	s_dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
	s_dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
	s_dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
	s_dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
	s_dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
	s_dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
	GFX_SET_FVF(s_dev, FVF);
	s_bound = (gfx_texture*) 1;
	bind(0, false);
}

void swfx_ui_rect(float x, float y, float w, float h, unsigned c)
{
	room(6);
	push(x, y, c, 0, 0, 0); push(x + w, y, c, 0, 0, 0); push(x, y + h, c, 0, 0, 0);
	push(x + w, y, c, 0, 0, 0); push(x + w, y + h, c, 0, 0, 0); push(x, y + h, c, 0, 0, 0);
}

void swfx_ui_end() { flush(); }

// ---------------------------------------------------------------- monitor overlay
static gfx_texture* s_overlay;
static int s_ow, s_oh;

bool swfx_load_overlay(gfx_device* dev, const char* path, int w, int h)
{
	s_dev = dev;
	FILE* f = fopen(path, "rb");
	if (!f) return false;
	if (s_overlay) { s_overlay->Release(); s_overlay = 0; }
#ifdef _XBOX
	HRESULT hr = dev->CreateTexture(w, h, 1, 0, D3DFMT_LIN_A8R8G8B8, D3DPOOL_DEFAULT, &s_overlay);
#else
	HRESULT hr = dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &s_overlay, NULL);
#endif
	if (FAILED(hr)) { fclose(f); return false; }
	D3DLOCKED_RECT lr;
	s_overlay->LockRect(0, &lr, NULL, 0);
	bool ok = true;
	for (int y = 0; y < h && ok; y++) ok = fread((char*) lr.pBits + y * lr.Pitch, 4, w, f) == (size_t) w;
	s_overlay->UnlockRect(0);
	fclose(f);
	s_ow = w;
	s_oh = h;
	return ok;
}

void swfx_draw_overlay(float px, float py, int dx, int dy, int dw, int dh)
{
	gfx_viewport view = { (DWORD) dx, (DWORD) dy, (DWORD) dw, (DWORD) dh, 0.0f, 1.0f };
	s_dev->SetViewport(&view);
	s_dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
	s_dev->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALL);
	s_dev->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
	s_bound = (gfx_texture*) 1;
	bind(s_overlay, true);
	if (dw == s_ow && dh == s_oh) GFX_FILTER(s_dev, D3DTEXF_POINT);
	else GFX_FILTER(s_dev, D3DTEXF_LINEAR);
#ifdef _XBOX
	float u = (float) s_ow, v = (float) s_oh;	// linear textures take coordinates in texels
#else
	float u = 1, v = 1;
#endif
	float x0 = (float) dx, y0 = (float) dy, x1 = (float) (dx + dw), y1 = (float) (dy + dh);
	DWORD white = 0xFFFFFFFF;
	push(x0, y0, white, 0, 0, 0); push(x1, y0, white, 0, u, 0); push(x0, y1, white, 0, 0, v);
	push(x1, y0, white, 0, u, 0); push(x1, y1, white, 0, u, v); push(x0, y1, white, 0, 0, v);
	flush();
	bind(0, false);
	if (px >= 0 && py >= 0)
	{
		push(px, py, 0xFF202020, 0, 0, 0); push(px + 19, py + 17, 0xFF202020, 0, 0, 0); push(px, py + 26, 0xFF202020, 0, 0, 0);
		push(px + 2, py + 4, 0xFFFFF8E8, 0, 0, 0); push(px + 15, py + 16, 0xFFFFF8E8, 0, 0, 0); push(px + 2, py + 22, 0xFFFFF8E8, 0, 0, 0);
		flush();
	}
}
