# SPDX-License-Identifier: GPL-3.0-only
# Builds SwfX for the original Xbox and lays out the folder to copy to the console, in dist/SwfX-xbox.
# Needs RXDK, CMake and Ninja.   python xbox.py [library address]
import os, shutil, subprocess, sys
root = os.path.dirname(os.path.abspath(__file__))
rxdk = os.environ.get("RXDK", r"C:\ProgramData\RXDK")
build = os.path.join(root, "out", "xbox")
def run(*args):
    subprocess.run(args, check=True, cwd=root)
patch = os.path.join(root, "native", "nexgen.patch")
if not os.environ.get("SWFX_KEEP_ENGINE") and subprocess.run(["git", "-C", os.path.join(root, "nexgen"), "apply", "--reverse", "--check", patch], capture_output=True).returncode:
    run("git", "-C", os.path.join(root, "nexgen"), "apply", patch)
run("cmake", "-S", root, "-B", build, "-G", "Ninja", "-DCMAKE_TOOLCHAIN_FILE=" + os.path.join(rxdk, "tools", "cmake", "RxdkToolchain.cmake").replace("\\", "/"),
    "-DCMAKE_BUILD_TYPE=Release", "-DRXDK_CXX_STANDARD=c++20", "-DRXDK_CXX_EXCEPTIONS=OFF")
run("cmake", "--build", build, "--target", "showcase")
# the engine names the disc after its own demos: pack the program again under SwfX's name, with gameswf's deeper stack
exe = next(os.path.join(d, f) for d, _, fs in os.walk(build) for f in fs if f == "swfx.exe")
run(os.path.join(rxdk, "tools", "Rxdk.Cli.exe"), "make-xbe", "--exe", exe, "--image-build", os.path.join(root, "xbox", "image.json"))
xbe = os.path.splitext(exe)[0] + ".xbe"
dist = os.path.join(root, "dist", "SwfX-xbox")
os.makedirs(dist, exist_ok=True)
shutil.copy2(xbe, os.path.join(dist, "default.xbe"))
shutil.copytree(os.path.join(root, "media"), os.path.join(dist, "media"), dirs_exist_ok=True)
if len(sys.argv) > 1:
    with open(os.path.join(dist, "swfx.ini"), "w") as f:
        f.write("library=%s\n" % sys.argv[1])
print("->", dist)
