// SPDX-License-Identifier: GPL-3.0-only
// One renderer for both machines: Direct3D 8 on the Xbox, Direct3D 9 on Windows.
#pragma once
#ifdef _XBOX
#include <xtl.h>
#include <xgraphics.h>
typedef IDirect3DDevice8 gfx_device;
typedef IDirect3DTexture8 gfx_texture;
typedef D3DVIEWPORT8 gfx_viewport;
#define GFX_SET_FVF(d, f) (d)->SetVertexShader(f)
#define GFX_FILTER(d, min_mag) do { (d)->SetTextureStageState(0, D3DTSS_MINFILTER, min_mag); (d)->SetTextureStageState(0, D3DTSS_MAGFILTER, min_mag); } while (0)
#define GFX_ADDRESS(d, m) do { (d)->SetTextureStageState(0, D3DTSS_ADDRESSU, m); (d)->SetTextureStageState(0, D3DTSS_ADDRESSV, m); } while (0)
#define GFX_MAX_TEXTURE 1024
#else
#include <windows.h>
#include <d3d9.h>
typedef IDirect3DDevice9 gfx_device;
typedef IDirect3DTexture9 gfx_texture;
typedef D3DVIEWPORT9 gfx_viewport;
#define GFX_SET_FVF(d, f) (d)->SetFVF(f)
#define GFX_FILTER(d, min_mag) do { (d)->SetSamplerState(0, D3DSAMP_MINFILTER, min_mag); (d)->SetSamplerState(0, D3DSAMP_MAGFILTER, min_mag); } while (0)
#define GFX_ADDRESS(d, m) do { (d)->SetSamplerState(0, D3DSAMP_ADDRESSU, m); (d)->SetSamplerState(0, D3DSAMP_ADDRESSV, m); } while (0)
#define GFX_MAX_TEXTURE 4096
#define D3DCOLORWRITEENABLE_ALL 0x0000000F
#endif

void swfx_log(const char* fmt, ...);

struct swfx_renderer_stats { int triangles, draws, texture_kb; };

namespace gameswf { struct render_handler; }

// Flat rectangles for the host's own screens (the file explorer): begin, any number of rects, end.
void swfx_ui_begin(int x, int y, int w, int h);
void swfx_ui_rect(float x, float y, float w, float h, unsigned argb);
void swfx_ui_end();

// The stage (where the movie is drawn) is a rectangle of the back buffer.
gameswf::render_handler* swfx_create_renderer(gfx_device* dev);
swfx_renderer_stats swfx_get_stats();
bool swfx_cursor_hidden();

// The monitor overlay (w x h as made by crt.py), drawn into the rectangle (dx, dy, dw, dh), then a pointer
// at (px, py) if both are >= 0.
bool swfx_load_overlay(gfx_device* dev, const char* path, int w, int h);
void swfx_draw_overlay(float px, float py, int dx, int dy, int dw, int dh);
