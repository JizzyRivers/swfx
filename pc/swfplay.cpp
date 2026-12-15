// SPDX-License-Identifier: GPL-3.0-only
// swfplay -- headless gameswf host: software renderer + scripted input, for testing SWFs on a PC.
//   swfplay movie.swf script.txt
// script lines: run N | mouse X Y BUTTONS | click X Y | key CODE 0|1 | shot NAME
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include "base/image.h"
#include "base/tu_file.h"
#include "gameswf/gameswf.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_root.h"
#include "gameswf/gameswf_types.h"
#include "gameswf/gameswf_sprite.h"

using namespace gameswf;

extern double swfx_clock_ms;

static const int W = 800, H = 420;

struct soft_bitmap : public bitmap_info
{
	int w = 0, h = 0;
	std::vector<Uint8> px;	// RGBA
	int get_width() const override { return w; }
	int get_height() const override { return h; }
};

static void dump_bitmap(const soft_bitmap* b)
{
	static int n = 0;
	if (!getenv("SWFPLAY_DUMP") || b->w < 32) return;
	char name[64];
	snprintf(name, sizeof(name), "bm%03d_%dx%d.ppm", n++, b->w, b->h);
	FILE* f = fopen(name, "wb");
	fprintf(f, "P6\n%d %d\n255\n", b->w, b->h);
	for (size_t i = 0; i < (size_t) b->w * b->h; i++) fwrite(&b->px[i * 4], 1, 3, f);
	fclose(f);
}

static soft_bitmap* make_bitmap(const Uint8* data, int w, int h, int pitch, int bpp)
{
	soft_bitmap* b = new soft_bitmap;
	b->w = w;
	b->h = h;
	b->px.resize((size_t) w * h * 4);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++)
		{
			const Uint8* s = data + y * pitch + x * bpp;
			Uint8* d = &b->px[((size_t) y * w + x) * 4];
			if (bpp == 1) { d[0] = d[1] = d[2] = 255; d[3] = s[0]; }
			else { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = bpp == 4 ? s[3] : 255; }
		}
	dump_bitmap(b);
	return b;
}

struct soft_renderer : public gameswf::render_handler
{
	Uint8 fb[W * H * 3];
	Uint8 mask[W * H];
	int mask_level = 0;
	bool submitting = false;
	matrix mat;
	cxform cx;
	float sx = 1, sy = 1, ox = 0, oy = 0;	// movie twips -> pixels
	struct style { int mode = 0; rgba color; soft_bitmap* bm = 0; matrix m; bool clamp = false; } fill[2];
	bool line_on = false;
	rgba line_color;
	float line_width = 0;
	long triangles = 0;

	bitmap_info* create_bitmap_info_empty() override { return new soft_bitmap; }
	bitmap_info* create_bitmap_info_alpha(int w, int h, unsigned char* data) override { return make_bitmap(data, w, h, w, 1); }
	bitmap_info* create_bitmap_info_rgb(image::rgb* im) override { return make_bitmap(im->m_data, im->m_width, im->m_height, im->m_pitch, 3); }
	bitmap_info* create_bitmap_info_rgba(image::rgba* im) override { return make_bitmap(im->m_data, im->m_width, im->m_height, im->m_pitch, 4); }
	video_handler* create_video_handler() override { return 0; }

	void begin_display(rgba bg, int vx, int vy, int vw, int vh, float x0, float x1, float y0, float y1) override
	{
		sx = vw / (x1 - x0);
		sy = vh / (y1 - y0);
		ox = vx - x0 * sx;
		oy = vy - y0 * sy;
		for (int i = 0; i < W * H; i++) { fb[i * 3] = bg.m_r; fb[i * 3 + 1] = bg.m_g; fb[i * 3 + 2] = bg.m_b; }
		memset(mask, 0, sizeof(mask));
		mask_level = 0;
		submitting = false;
		triangles = 0;
	}
	void end_display() override {}
	void set_matrix(const matrix& m) override { mat = m; }
	void set_cxform(const cxform& c) override { cx = c; }
	void fill_style_disable(int side) override { fill[side].mode = 0; }
	void fill_style_color(int side, const rgba& c) override { fill[side].mode = 1; fill[side].color = cx.transform(c); }
	void fill_style_bitmap(int side, bitmap_info* bi, const matrix& m, gameswf::render_handler::bitmap_wrap_mode wm, gameswf::render_handler::bitmap_blend_mode) override
	{
		fill[side].mode = 2;
		fill[side].bm = static_cast<soft_bitmap*>(bi);
		fill[side].m = m;
		fill[side].clamp = wm == gameswf::render_handler::WRAP_CLAMP;
	}
	void line_style_disable() override { line_on = false; }
	void line_style_color(rgba c) override { line_on = true; line_color = cx.transform(c); }
	void line_style_width(float w) override { line_width = w; }
	void set_antialiased(bool) override {}
	bool test_stencil_buffer(const rect&, Uint8) override { return false; }
	int blend = 0;
	void set_blend_mode(Uint8 m) override { blend = m; }
	void begin_submit_mask() override { submitting = true; }
	void end_submit_mask() override { submitting = false; mask_level++; }
	void disable_mask() override
	{
		if (mask_level > 0) mask_level--;
		for (int i = 0; i < W * H; i++) if (mask[i] > mask_level) mask[i] = (Uint8) mask_level;
	}
	bool is_visible(const rect&) override { return true; }
	void open() override {}

	static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

	void plot(int i, const rgba& c)
	{
		if (submitting) { if (mask[i] == mask_level) mask[i] = (Uint8) (mask_level + 1); return; }
		if (mask_level && mask[i] < mask_level) return;
		Uint8* d = fb + i * 3;
		int a = c.m_a;
		int s[3] = { c.m_r, c.m_g, c.m_b };
		for (int k = 0; k < 3; k++)
			if (blend == 3) s[k] = s[k] * d[k] / 255;
			else if (blend == 4) s[k] = 255 - (255 - s[k]) * (255 - d[k]) / 255;
			else if (blend == 5) s[k] = s[k] > d[k] ? s[k] : d[k];
			else if (blend == 8) s[k] = clampi(s[k] + d[k], 0, 255);
			else if (blend == 9) s[k] = clampi(d[k] - s[k], 0, 255);
		d[0] = (Uint8) ((s[0] * a + d[0] * (255 - a)) / 255);
		d[1] = (Uint8) ((s[1] * a + d[1] * (255 - a)) / 255);
		d[2] = (Uint8) ((s[2] * a + d[2] * (255 - a)) / 255);
	}

	rgba sample(const soft_bitmap* bm, float u, float v, bool clamp)
	{
		int x = (int) floorf(u), y = (int) floorf(v);
		if (clamp) { x = clampi(x, 0, bm->w - 1); y = clampi(y, 0, bm->h - 1); }
		else { x %= bm->w; if (x < 0) x += bm->w; y %= bm->h; if (y < 0) y += bm->h; }
		const Uint8* p = &bm->px[((size_t) y * bm->w + x) * 4];
		rgba c(p[0], p[1], p[2], p[3]);
		return cx.transform(c);
	}

	// p: screen corners; t: per-corner texture pixel coords (bitmap fills only).
	void triangle(const point* p, const point* t, const rgba& flat, const soft_bitmap* bm, bool clamp)
	{
		float area = (p[1].m_x - p[0].m_x) * (p[2].m_y - p[0].m_y) - (p[2].m_x - p[0].m_x) * (p[1].m_y - p[0].m_y);
		if (area == 0 || (bm && (bm->w == 0 || bm->h == 0))) return;
		float minx = p[0].m_x, maxx = p[0].m_x, miny = p[0].m_y, maxy = p[0].m_y;
		for (int i = 1; i < 3; i++)
		{
			minx = fminf(minx, p[i].m_x); maxx = fmaxf(maxx, p[i].m_x);
			miny = fminf(miny, p[i].m_y); maxy = fmaxf(maxy, p[i].m_y);
		}
		int x0 = clampi((int) floorf(minx), 0, W), x1 = clampi((int) ceilf(maxx), 0, W);
		int y0 = clampi((int) floorf(miny), 0, H), y1 = clampi((int) ceilf(maxy), 0, H);
		triangles++;
		for (int y = y0; y < y1; y++)
			for (int x = x0; x < x1; x++)
			{
				float px = x + 0.5f, py = y + 0.5f;
				float w0 = ((p[1].m_x - px) * (p[2].m_y - py) - (p[2].m_x - px) * (p[1].m_y - py)) / area;
				float w1 = ((p[2].m_x - px) * (p[0].m_y - py) - (p[0].m_x - px) * (p[2].m_y - py)) / area;
				float w2 = 1 - w0 - w1;
				if (w0 < 0 || w1 < 0 || w2 < 0) continue;
				if (bm)
					plot(y * W + x, sample(bm, w0 * t[0].m_x + w1 * t[1].m_x + w2 * t[2].m_x,
						w0 * t[0].m_y + w1 * t[1].m_y + w2 * t[2].m_y, clamp));
				else
					plot(y * W + x, flat);
			}
	}

	point to_screen(const point& shape)
	{
		point m;
		mat.transform(&m, shape);
		return point(m.m_x * sx + ox, m.m_y * sy + oy);
	}

	void mesh(const void* coords, int n, int step)
	{
		const Sint16* c = (const Sint16*) coords;
		const style& s = fill[0];
		if (!s.mode && !submitting) return;
		for (int i = 0; i + 2 < n; i += step)
		{
			point p[3], t[3];
			for (int k = 0; k < 3; k++)
			{
				point shape(c[(i + k) * 2], c[(i + k) * 2 + 1]);
				p[k] = to_screen(shape);
				if (s.mode == 2) s.m.transform(&t[k], shape);
			}
			triangle(p, t, s.color, s.mode == 2 ? s.bm : 0, s.clamp);
		}
	}
	void draw_mesh_strip(const void* coords, int n) override { mesh(coords, n, 1); }
	void draw_triangle_list(const void* coords, int n) override { mesh(coords, n, 3); }

	void draw_line_strip(const void* coords, int n) override
	{
		if (!line_on) return;
		const Sint16* c = (const Sint16*) coords;
		float hw = fmaxf(0.5f, line_width * sx * mat.get_max_scale() * 0.5f);
		for (int i = 0; i + 1 < n; i++)
		{
			point a = to_screen(point(c[i * 2], c[i * 2 + 1])), b = to_screen(point(c[i * 2 + 2], c[i * 2 + 3]));
			float dx = b.m_x - a.m_x, dy = b.m_y - a.m_y, len = sqrtf(dx * dx + dy * dy);
			if (len == 0) continue;
			float nx = -dy / len * hw, ny = dx / len * hw;
			point q[4] = { point(a.m_x + nx, a.m_y + ny), point(b.m_x + nx, b.m_y + ny), point(a.m_x - nx, a.m_y - ny), point(b.m_x - nx, b.m_y - ny) };
			triangle(q, q, line_color, 0, false);
			triangle(q + 1, q + 1, line_color, 0, false);
		}
	}

	void draw_bitmap(const matrix& m, bitmap_info* bi, const rect& r, const rect& uv, rgba color) override
	{
		soft_bitmap* bm = static_cast<soft_bitmap*>(bi);
		point corner[4] = { point(r.m_x_min, r.m_y_min), point(r.m_x_max, r.m_y_min), point(r.m_x_min, r.m_y_max), point(r.m_x_max, r.m_y_max) };
		point tc[4] = { point(uv.m_x_min, uv.m_y_min), point(uv.m_x_max, uv.m_y_min), point(uv.m_x_min, uv.m_y_max), point(uv.m_x_max, uv.m_y_max) };
		point p[4], t[4];
		for (int k = 0; k < 4; k++)
		{
			point q;
			m.transform(&q, corner[k]);
			p[k] = point(q.m_x * sx + ox, q.m_y * sy + oy);
			t[k] = point(tc[k].m_x * bm->w, tc[k].m_y * bm->h);
		}
		cxform saved = cx;
		cx = cxform::identity;
		(void) color;
		triangle(p, t, color, bm, true);
		triangle(p + 1, t + 1, color, bm, true);
		cx = saved;
	}

	void save(const char* name)
	{
		FILE* f = fopen(name, "wb");
		if (!f) return;
		fprintf(f, "P6\n%d %d\n255\n", W, H);
		fwrite(fb, 1, sizeof(fb), f);
		fclose(f);
	}
};

// the display tree under a clip, with each part's box in stage pixels
static void tree(character* ch, int level)
{
	matrix w = ch->get_world_matrix();
	rect b;
	b.m_x_min = b.m_y_min = 0; b.m_x_max = b.m_y_max = 0;
	sprite_instance* s = cast_to<sprite_instance>(ch);
	character_def* def = ch->get_character_def();
	printf("%*s%d '%s' d=%d clip=%d vis=%d blend=%d frame=%d m=[%.3f %.3f %.1f | %.3f %.3f %.1f]", level * 2, "", ch->get_id(), ch->get_name().c_str(),
		ch->get_depth(), ch->get_clip_depth(), ch->m_visible ? 1 : 0, ch->m_blend_mode, s ? s->get_current_frame() : -1,
		(float) ch->get_matrix().m_[0][0], (float) ch->get_matrix().m_[0][1], (float) ch->get_matrix().m_[0][2] / 20.0f,
		(float) ch->get_matrix().m_[1][0], (float) ch->get_matrix().m_[1][1], (float) ch->get_matrix().m_[1][2] / 20.0f);
	if (!s && def) { def->get_bound(&b); rect o; o.enclose_transformed_rect(w, b); printf(" box=(%.0f,%.0f %.0fx%.0f)", o.m_x_min / 20, o.m_y_min / 20, (o.m_x_max - o.m_x_min) / 20, (o.m_y_max - o.m_y_min) / 20); }
	printf("\n");
	if (s) for (int i = 0; i < s->m_display_list.size(); i++) tree(s->m_display_list.get_character(i), level + 1);
}

static int s_errors = 0;
static void log_callback(bool error, const char* message)
{
	if (error) s_errors++;
	fputs(message, stdout);
}
static tu_file* open_file(const char* path) { return new tu_file(path, "rb"); }

int main(int argc, char** argv)
{
	if (argc < 3) { fprintf(stderr, "usage: swfplay movie.swf script.txt\n"); return 2; }
	setvbuf(stdout, 0, _IONBF, 0);
	register_log_callback(log_callback);
	register_file_opener_callback(open_file);
	static soft_renderer r;
	gameswf::set_render_handler(&r);

	gc_ptr<player> pl = new player();
	gc_ptr<root> m = pl->load_file(argv[1]);
	if (m == NULL) { fprintf(stderr, "cannot load %s\n", argv[1]); return 1; }
	m->set_display_viewport(0, 0, W, H);
	float dt = 1.0f / m->get_movie_fps();
	printf("loaded: %dx%d @ %.0f fps\n", m->get_movie_width(), m->get_movie_height(), m->get_movie_fps());

	FILE* script = fopen(argv[2], "r");
	if (!script) { fprintf(stderr, "no script\n"); return 1; }
	int mx = 0, my = 0, buttons = 0, frame = 0;
	auto step = [&](int n) {
		for (int i = 0; i < n; i++, frame++)
		{
			swfx_clock_ms = frame * dt * 1000.0;
			m->notify_mouse_state(mx, my, buttons);
			m->advance(dt);
			m->display();
		}
	};
	char line[256], name[200];
	int a, b, c;
	while (fgets(line, sizeof(line), script))
	{
		if (sscanf(line, "run %d", &a) == 1) step(a);
		else if (sscanf(line, "mouse %d %d %d", &a, &b, &c) == 3) { mx = a; my = b; buttons = c; }
		else if (sscanf(line, "click %d %d", &a, &b) == 2)
		{
			mx = a; my = b;
			buttons = 0; step(2);
			buttons = 1; step(2);
			buttons = 0; step(2);
		}
		else if (sscanf(line, "key %d %d", &a, &b) == 2) pl->notify_key_event((key::code) a, b != 0);
		else if (strncmp(line, "tree", 4) == 0) tree(m->get_root_movie(), 0);
		else if (sscanf(line, "var %199s", name) == 1) { const char* v = m->get_variable(name); printf("var %s = %s\n", name, v ? v : "(null)"); }
		else if (sscanf(line, "verbose %d", &a) == 1) gameswf::set_verbose_action(a != 0);
		else if (sscanf(line, "shot %199s", name) == 1)
		{
			r.save(name);
			printf("shot %s at frame %d, %ld triangles, %d errors\n", name, frame, r.triangles, s_errors);
		}
	}
	fclose(script);
	return 0;
}
