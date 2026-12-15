// SPDX-License-Identifier: GPL-3.0-only
// The Swf namespace in Nexgen Redux scripts: SWF drawing on the engine's canvas, its sound on the engine's mixer,
// and keys, mouse and gamepad from the engine's input.
#include "swf_host.h"

#include "bindings/bindings.h"
#include "bindings/script_refs.h"
#include "script/bind.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <scriptarray/scriptarray.h>

namespace
{
    using namespace nx;

    struct CanvasSink : swfx::Sink
    {
        Services* services = nullptr;
        std::vector<Asset*> pictures;     // by Texture - 1; an Asset here only carries the texture to the canvas
        std::vector<u32> spare;
        std::vector<Vec2> places, uvs;
        std::vector<u32> indices;
        bool masked = false;
        // Only inside draw(). A script's hitTest() on a shape also asks for drawing, during update, where the
        // engine has no frame to draw into.
        bool drawing = false;

        swfx::Texture createTexture(const unsigned char* rgba, int width, int height) override
        {
            const gpu::Texture texture = services->device->createTexture(gpu::rgbaTexture(rgba, static_cast<u32>(width), static_cast<u32>(height)));
            if (!texture)
            {
                return 0;
            }
            Asset* picture = new Asset();
            picture->texture = texture;
            picture->width = static_cast<u32>(width);
            picture->height = static_cast<u32>(height);
            picture->ready = true;
            if (!spare.empty())
            {
                const u32 at = spare.back();
                spare.pop_back();
                pictures[at] = picture;
                return at + 1;
            }
            pictures.push_back(picture);
            return static_cast<swfx::Texture>(pictures.size());
        }

        void destroyTexture(swfx::Texture texture) override
        {
            services->canvas->finish();   // nothing waiting to be drawn may still use it
            Asset*& picture = pictures[texture - 1];
            services->device->destroyTexture(picture->texture);
            delete picture;
            picture = nullptr;
            spare.push_back(texture - 1);
        }

        static gpu::Blend blendOf(int flash)
        {
            switch (flash)
            {
            case 3: return gpu::Blend::Multiply;
            case 4: return gpu::Blend::Screen;
            case 5: return gpu::Blend::Lighten;
            case 6: return gpu::Blend::Darken;
            case 8: return gpu::Blend::Additive;
            case 9: return gpu::Blend::Subtract;
            default: return gpu::Blend::Alpha;
            }
        }

        void triangles(swfx::Texture texture, bool repeat, const swfx::Point* points, int count, const swfx::Color& tint, int flashBlend) override
        {
            if (!drawing)
            {
                return;
            }
            Canvas& canvas = *services->canvas;
            const Asset* picture = texture ? pictures[texture - 1] : nullptr;
            if (picture && repeat)
            {
                services->device->setTextureSampling(picture->texture, gpu::Wrap::Repeat, 0);
            }
            Color color = { tint.r, tint.g, tint.b, tint.a };
            if (flashBlend == 3)   // multiply takes no account of alpha: fade toward white instead
            {
                color = { 1 - color.a + color.r * color.a, 1 - color.a + color.g * color.a, 1 - color.a + color.b * color.a, color.a };
            }
            canvas.setBlend(blendOf(flashBlend));
            // the canvas collects a few thousand corners at a time
            for (int start = 0; start < count; start += 3072)
            {
                const u32 n = static_cast<u32>(count - start < 3072 ? count - start : 3072);
                places.resize(n);
                uvs.resize(n);
                indices.resize(n);
                for (u32 i = 0; i < n; i++)
                {
                    const swfx::Point& p = points[start + static_cast<int>(i)];
                    places[i] = Vec2(p.x, p.y);
                    uvs[i] = Vec2(p.u, p.v);
                    indices[i] = i;
                }
                canvas.mesh(picture, places.data(), uvs.data(), nullptr, n, indices.data(), n, color);
            }
            canvas.setBlend(gpu::Blend::Alpha);
        }

        void maskBegin() override { if (drawing) { services->canvas->mask(); masked = true; } }
        void maskShow() override { if (drawing) services->canvas->masked(true); }
        void maskEnd() override { if (drawing) { services->canvas->unmask(); masked = false; } }
    };

    // The SWF's sound, handed to the engine as a stream it plays.
    struct Sound
    {
        static constexpr u32 kRoom = 16384, kAhead = 4096;   // frames: about a tenth of a second ahead
        i16 samples[kRoom * 2] = {};
        i16 block[1024 * 2] = {};
        SoundStream stream;
        SoundData data;
        Voice voice;

        static void release(void* sound) { delete static_cast<Sound*>(sound); }
    };

    CanvasSink* g_sink = nullptr;
    Services* g_services = nullptr;
    Sound* g_sound = nullptr;
    bool g_keys[static_cast<size_t>(Key::Count)] = {};
    bool g_padKeys[256] = {};
    Vec2 g_pointer;          // where the SWF's mouse is, in design units
    Vec2 g_mouseWas;

    void startSound()
    {
        g_sound = new Sound();
        g_sound->stream.samples = g_sound->samples;
        g_sound->stream.capacity = Sound::kRoom;
        g_sound->stream.channels = 2;
        g_sound->data.kind = SoundKind::Stream;
        g_sound->data.channels = 2;
        g_sound->data.rate = 44100;
        g_sound->data.data = reinterpret_cast<u8*>(&g_sound->stream);
        PlayOptions options;
        options.priority = 255;
        g_sound->voice = g_services->audio->playOwn(g_sound->data, g_sound, Sound::release, options);
        if (!g_sound->voice)
        {
            delete g_sound;
            g_sound = nullptr;
        }
    }

    void feedSound()
    {
        if (!g_sound)
        {
            return;
        }
        while (g_sound->stream.waiting() + 1024 <= Sound::kAhead)
        {
            swfx::mix(g_sound->block, 1024);
            g_sound->stream.write(g_sound->block, 1024);
        }
    }

    void stopSound()
    {
        if (g_sound)
        {
            g_services->audio->stop(g_sound->voice, 0);   // releases it
            g_sound = nullptr;
        }
    }

    int flashKey(Key key)
    {
        const u32 k = static_cast<u32>(key);
        if (k >= static_cast<u32>(Key::A) && k <= static_cast<u32>(Key::Z)) return 'A' + static_cast<int>(k - static_cast<u32>(Key::A));
        if (k >= static_cast<u32>(Key::Num0) && k <= static_cast<u32>(Key::Num9)) return '0' + static_cast<int>(k - static_cast<u32>(Key::Num0));
        switch (key)
        {
        case Key::Up: return 38;
        case Key::Down: return 40;
        case Key::Left: return 37;
        case Key::Right: return 39;
        case Key::Space: return 32;
        case Key::Enter: return 13;
        case Key::Backspace: return 8;
        case Key::Shift: return 16;
        case Key::Control: return 17;
        default: return 0;       // Escape is the engine's menu, Tab goes back to the list
        }
    }

    void releaseKeys()
    {
        for (u32 k = 0; k < static_cast<u32>(Key::Count); k++)
        {
            if (g_keys[k]) swfx::key(flashKey(static_cast<Key>(k)), false);
            g_keys[k] = false;
        }
    }

    // A gamepad plays too: the left stick and d-pad are the arrows, the right stick moves the pointer, the right
    // trigger or A clicks, B is space, X is enter.
    bool pad(const InputState&, const Gamepad& g, float seconds)
    {
        const auto send = [](int code, bool down) {
            if (down != g_padKeys[code])
            {
                g_padKeys[code] = down;
                swfx::key(code, down);
            }
        };
        send(37, g.down(Button::Left) || g.leftX < -0.5f);
        send(39, g.down(Button::Right) || g.leftX > 0.5f);
        send(38, g.down(Button::Up) || g.leftY > 0.5f);
        send(40, g.down(Button::Down) || g.leftY < -0.5f);
        send(32, g.down(Button::B));
        send(13, g.down(Button::X));
        g_pointer.x += g.rightX * 800 * seconds;
        g_pointer.y -= g.rightY * 800 * seconds;
        return g.down(Button::A) || g.rightTrigger > 0.4f;
    }

    // For unattended tests: SWFX_SCRIPT names a file of "frame click x y" and "frame key code 0|1" lines, frames
    // counted in updates and positions in the movie's own pixels.
    struct Step { int frame; bool isKey; int a, b; };
    std::vector<Step> g_script;
    int g_frame = 0, g_clickLeft = 0, g_clickX = 0, g_clickY = 0;

    void loadScript()
    {
        g_frame = 0;
        g_script.clear();
        const char* path = getenv("SWFX_SCRIPT");
        FILE* f = path ? fopen(path, "r") : nullptr;
        if (!f) return;
        Step s;
        char what[8];
        while (fscanf(f, "%d %7s %d %d", &s.frame, what, &s.a, &s.b) == 4)
        {
            s.isKey = what[0] == 'k';
            g_script.push_back(s);
        }
        fclose(f);
    }

    bool scripted()
    {
        g_frame++;
        for (const Step& s : g_script)
        {
            if (s.frame != g_frame) continue;
            if (s.isKey) swfx::key(s.a, s.b != 0);
            else { g_clickX = s.a; g_clickY = s.b; g_clickLeft = 12; }
        }
        if (g_clickLeft == 0) return false;
        g_clickLeft--;
        swfx::mouseInMovie(g_clickX, g_clickY, g_clickLeft < 8 && g_clickLeft > 2 ? 1 : 0);
        return true;
    }

    void close();

    void update(float seconds)
    {
        if (!swfx::isOpen())
        {
            return;
        }
        const InputState& raw = g_services->input->raw();
        for (u32 k = 1; k < static_cast<u32>(Key::Count); k++)
        {
            const int code = flashKey(static_cast<Key>(k));
            if (code && raw.keys[k] != g_keys[k])
            {
                g_keys[k] = raw.keys[k];
                swfx::key(code, raw.keys[k]);
            }
        }
        const Vec2 mouse = g_services->canvas->toDesign(raw.mouseX, raw.mouseY);
        if (mouse.x != g_mouseWas.x || mouse.y != g_mouseWas.y)
        {
            g_mouseWas = mouse;
            g_pointer = mouse;
        }
        bool click = raw.mouseButtons[0];
        for (u32 i = 0; i < kMaxPads; i++)
        {
            if (raw.pads[i].connected)
            {
                if (raw.pads[i].down(Button::Back))   // back to the list, as Tab does
                {
                    close();
                    return;
                }
                click = pad(raw, raw.pads[i], seconds) || click;
                break;
            }
        }
        if (!scripted()) swfx::mouse(g_pointer.x, g_pointer.y, click ? 1 : 0);
        swfx::advance(seconds);
        feedSound();
    }

    void close()
    {
        releaseKeys();
        stopSound();
        swfx::close();
    }

    bool open(const std::string& path)
    {
        close();
        swfx::start(g_sink);
        if (!swfx::open(path))
        {
            return false;
        }
        startSound();
        loadScript();
        return true;
    }

    void draw(Canvas* canvas, float x, float y, float w, float h)
    {
        if (!swfx::isOpen())
        {
            return;
        }
        canvas->push();
        canvas->clip(x, y, w, h);
        g_sink->drawing = true;
        swfx::display(x, y, w, h);
        if (g_sink->masked)
        {
            g_sink->maskEnd();
        }
        g_sink->drawing = false;
        canvas->pop();
    }

    CScriptArray* strings(const std::vector<std::string>& values)
    {
        CScriptArray* a = CScriptArray::Create(asGetActiveContext()->GetEngine()->GetTypeInfoByDecl("array<string>"), static_cast<asUINT>(values.size()));
        for (size_t i = 0; a && i < values.size(); i++)
        {
            *static_cast<std::string*>(a->At(static_cast<asUINT>(i))) = values[i];
        }
        return a;
    }
    // Folders end with a slash.
    CScriptArray* list(const std::string& folder)
    {
        std::vector<std::string> paths;
        for (const swfx::Entry& e : swfx::list(folder)) paths.push_back(e.path);
        return strings(paths);
    }
    std::string parent(const std::string& folder) { return swfx::parent(folder); }
    std::string label(const std::string& path) { return swfx::label(path); }
    std::string library() { return swfx::library(); }
    std::string cached(const std::string& url) { return swfx::cached(url); }
    void netOpen(const std::string& url) { swfx::netOpen(url); }
    void netGet(const std::string& url) { swfx::netGet(url); }
    void netGetAll() { swfx::netGetAll(); }
    void netCancel() { swfx::netCancel(); }
    bool netBusy() { return swfx::netBusy(); }
    int netPoll() { return static_cast<int>(swfx::netPoll()); }
    std::string netResult() { return swfx::netResult(); }
    std::string netStatus() { return swfx::netStatus(); }
    std::string warning(const std::string& path) { return swfx::warning(path); }
    std::string title() { return swfx::title(); }
    bool isOpen() { return swfx::isOpen(); }
    Vec2 pointer() { return g_pointer; }
}

namespace nx
{
    void swfxBind(Binder& b, Services& s)
    {
        g_services = &s;
        g_sink = new CanvasSink();
        g_sink->services = &s;
        b.section("Swf", "Flash movies and games (ActionScript 1 and 2). One is open at a time.");
        b.names("Swf");
        b.function("bool open(const string &in path)", NX_FN(open), "Opens a .swf file, closing any other.");
        b.function("void close()", NX_FN(close), "Closes it.");
        b.function("bool isOpen()", NX_FN(isOpen), "Whether one is open.");
        b.function("string title()", NX_FN(title), "Its file name.");
        b.function("string warning(const string &in path)", NX_FN(warning), "Why a file won't work properly, or empty.");
        b.function("void update(float dt)", NX_FN(update), "Plays it on, with the keys, mouse and gamepad: once a frame.");
        b.function("void draw(Canvas@ c, float x, float y, float width, float height)", NX_FN(draw), "Draws it, as large as fits in this box.");
        b.function("Vec2 pointer()", NX_FN(pointer), "Where its mouse is, in design units: the mouse, or where the right stick has put it.");
        b.function("array<string>@ list(const string &in folder)", NX_FN(list), "Folders (ending with /) and .swf files in a folder; the drives and the network library for an empty one.");
        b.function("string parent(const string &in folder)", NX_FN(parent), "The folder a folder is in.");
        b.function("string label(const string &in path)", NX_FN(label), "A file's or folder's name, for reading.");
        b.function("string library()", NX_FN(library), "The network library's address, from swfx.ini, or empty.");
        b.function("string cached(const string &in url)", NX_FN(cached), "Where the copy of a library file is, or empty.");
        b.function("void netOpen(const string &in url)", NX_FN(netOpen), "Fetches a library folder's list.");
        b.function("void netGet(const string &in url)", NX_FN(netGet), "Fetches a library file to play.");
        b.function("void netGetAll()", NX_FN(netGetAll), "Fetches every file of the last folder that has no copy yet.");
        b.function("void netCancel()", NX_FN(netCancel), "Stops fetching.");
        b.function("bool netBusy()", NX_FN(netBusy), "Whether something is being fetched.");
        b.function("int netPoll()", NX_FN(netPoll), "Once a frame: 1 when a folder has arrived, 2 when a file to play has.");
        b.function("string netResult()", NX_FN(netResult), "The folder or file netPoll() spoke of.");
        b.function("string netStatus()", NX_FN(netStatus), "Progress, or what went wrong.");
        b.names("");
    }
}
