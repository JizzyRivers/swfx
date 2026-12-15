# SPDX-License-Identifier: GPL-3.0-only
# Builds pc/swfplay.exe (headless test renderer) and swfx.exe (the Windows player) with MSVC: gameswf core (from its CMake source list) + bundled zlib and libjpeg.
import os, re, subprocess, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
g = os.path.join(root, "gameswf")
cm = open(os.path.join(g, "CMakeLists.txt")).read()
skip = ("sdl", "gameswf_embed", "gameswf_parser.cpp", "render_handler_ogl", "ogl.cpp", "demo.cpp", "sound_handler")
src = [os.path.join(g, s) for s in re.findall(r"^\s+((?:base|gameswf)/\S+\.c(?:pp)?)\s*$", cm, re.M)
       if not any(k in s.lower() for k in skip)]
tp = os.path.join(root, "third_party")
src += [os.path.join(tp, "zlib", f + ".c") for f in "adler32 compress crc32 deflate inffast inflate inftrees trees uncompr zutil".split()]
src += [os.path.join(tp, "jpeg", f) for f in sorted(os.listdir(os.path.join(tp, "jpeg"))) if f.endswith(".c")]
hosts = [os.path.join(root, "pc", "swfplay.cpp")]
player = [os.path.join(root, "player", "main_win.cpp"), os.path.join(root, "player", "audio.cpp"), os.path.join(root, "player", "browser.cpp"), os.path.join(root, "player", "net_win.cpp"), os.path.join(root, "player", "fonts_win.cpp"), os.path.join(root, "xbox", "render.cpp")]
out = os.path.join(root, "pc", "obj"); os.makedirs(out, exist_ok=True)
src += hosts + player
for f in os.listdir(out):
    if f.endswith(".obj"): os.remove(os.path.join(out, f))
defs = "WIN32 _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE TU_CONFIG_LINK_TO_THREAD=0 TU_USE_SDL=0 TU_CONFIG_LINK_TO_LIBPNG=0 TU_CONFIG_LINK_STATIC=1 USECSOURCE".split()
args = ["/nologo", "/c", "/O2", "/Zi", "/Oy-", "/MP", "/MT", "/EHsc", "/std:c++17", "/w", "/FIcompatibility_include.h"]
args += ["/D" + d for d in defs] + ["/I" + p for p in (g, os.path.join(tp, "zlib"), os.path.join(tp, "jpeg"), os.path.join(tp, "minimp3"), os.path.join(root, "player"))]
args += ['/Fo' + out.replace(os.sep, '/') + '/', '/Fd' + out.replace(os.sep, '/') + '/swfx.pdb', '/FS']
open(os.path.join(out, "cl.rsp"), "w").write("\n".join('"%s"' % a for a in args + src))
vc = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat"
bat = os.path.join(out, "b.bat")
names = lambda files: [os.path.splitext(os.path.basename(f))[0] + ".obj" for f in files]
core = [n for n in names(src) if n not in names(hosts + player)]
libs = "ws2_32.lib winmm.lib user32.lib gdi32.lib comdlg32.lib shell32.lib d3d9.lib winhttp.lib dbghelp.lib"
def link(exe, extra, flags=""):
    rsp = os.path.join(out, os.path.basename(exe) + ".rsp")
    open(rsp, "w").write("\n".join('"%s"' % os.path.join(out, n) for n in core + names(extra)))
    return 'link /nologo %s /OUT:"%s" @"%s" %s || exit /b 1\n' % (flags, exe, rsp, libs)
open(bat, "w").write('@call "%s" x86 >nul\ncl @"%s\\cl.rsp" || exit /b 1\n' % (vc, out)
                     + link(os.path.join(root, "pc", "swfplay.exe"), hosts)
                     + link(os.path.join(root, "swfx.exe"), player, "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /DEBUG /OPT:REF /OPT:ICF"))
r = subprocess.run(["cmd", "/c", bat], capture_output=True, text=True)
lines = (r.stdout + r.stderr).splitlines()
print("\n".join([l for l in lines if re.search(r"error|fatal|unresolved", l)][:40]))
print("exit", r.returncode, "sources", len(src))
