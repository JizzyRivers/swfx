# SPDX-License-Identifier: GPL-3.0-only
# Builds SwfX on the Nexgen Redux engine and puts it, with its media, in dist/SwfX. Needs CMake and Visual Studio 2022.
import os, shutil, subprocess, sys
root = os.path.dirname(os.path.abspath(__file__))
nexgen = os.path.join(root, "nexgen")
def run(*args, **kw):
    subprocess.run(args, check=True, cwd=root, **kw)
if not os.path.exists(os.path.join(nexgen, "engine", "third_party", "angelscript")):
    run("git", "submodule", "update", "--init", "--recursive")
# our one change to the engine: a hook for a game's native code
patch = os.path.join(root, "native", "nexgen.patch")
if subprocess.run(["git", "-C", nexgen, "apply", "--reverse", "--check", patch], capture_output=True).returncode:
    run("git", "-C", nexgen, "apply", patch)
build = os.path.join(root, "out", "nexgen")
run("cmake", "-S", root, "-B", build)
run("cmake", "--build", build, "--config", "Release", "--target", "showcase", "--parallel")
dist = os.path.join(root, "dist", "SwfX")
os.makedirs(dist, exist_ok=True)
shutil.copy2(os.path.join(build, "showcase", "Release", "swfx.exe"), dist)
shutil.copytree(os.path.join(root, "media"), os.path.join(dist, "media"), dirs_exist_ok=True)
print("->", dist)
