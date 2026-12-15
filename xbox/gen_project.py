# SPDX-License-Identifier: GPL-3.0-only
# Writes rxdk.project.json from gameswf's own source list, so the PC and Xbox builds stay in step.
import json, os, re
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
cm = open(os.path.join(root, "gameswf", "CMakeLists.txt")).read()
skip = ("sdl", "render_handler_ogl", "ogl.cpp", "demo.cpp", "dlmalloc.c", "sound_handler", "gameswf_embed", "gameswf_parser.cpp")
src = ["gameswf/" + s for s in re.findall(r"^\s+((?:base|gameswf)/\S+\.c(?:pp)?)\s*$", cm, re.M) if not any(k in s.lower() for k in skip)]
src += ["third_party/zlib/%s.c" % f for f in "adler32 compress crc32 deflate inffast inflate inftrees trees uncompr zutil".split()]
src += ["third_party/jpeg/" + f for f in sorted(os.listdir(os.path.join(root, "third_party", "jpeg"))) if f.endswith(".c")]
src += ["xbox/main.cpp", "xbox/render.cpp"]
libs = "libd3d8 libd3dx8 libxgraphics libdsound libxapi libc libcpp libkernel".split()
proj = {"name": "SwfX", "type": "executable", "defaultConfiguration": "Release", "configurations": {"Release": {
    "configuration": "release", "sources": src, "libraries": [l + ".lib" for l in libs],
    "includePaths": ["gameswf", "third_party/zlib", "third_party/jpeg", "xbox/compat"],
    "defines": "TU_CONFIG_LINK_TO_THREAD=0 TU_USE_SDL=0 TU_CONFIG_LINK_TO_LIBPNG=0 TU_CONFIG_LINK_STATIC=1 USECSOURCE".split(),
    "compileFlags": ["-w", "-Wno-register", "-include", "compatibility_include.h"],
    "deployPaths": ["data"], "forceCopy": True, "createIso": True, "outputDir": "out/Release",
    "imageBuild": {"stackSize": 1048576, "noLogo": True, "noLibWarn": True, "testId": "0x5452001E", "testName": "SwfX", "testVersion": "1"}}}}
open(os.path.join(root, "rxdk.project.json"), "w").write(json.dumps(proj, indent=2))
print(len(src), "sources")
