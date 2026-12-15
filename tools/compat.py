# SPDX-License-Identifier: GPL-3.0-only
# Runs many SWFs unattended in dist/SwfX (python build.py first) and sorts them by what went wrong.
#   python tools/compat.py <folder> [count] [frames]     results in test/compat/ (report.txt, screenshots)
import collections, concurrent.futures, os, random, re, shutil, subprocess, sys
from PIL import Image

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = os.path.join(root, "test", "compat")
os.makedirs(out, exist_ok=True)
game = os.path.join(root, "dist", "SwfX")
folder = sys.argv[1]
count = int(sys.argv[2]) if len(sys.argv) > 2 else 120
frames = int(sys.argv[3]) if len(sys.argv) > 3 else 500
files = sorted(os.path.join(d, f) for d, _, fs in os.walk(folder) for f in fs if f.lower().endswith(".swf"))
random.seed(1)          # the same sample every run, so results compare
files = random.sample(files, min(count, len(files)))


def run(item):
    i, path = item
    base = os.path.join(out, "%03d" % i)
    # click the middle a few times to get past title screens (positions in a 550x400 movie)
    with open(base + ".txt", "w") as f:
        f.write("%d click 275 200\n%d click 320 240\n" % (frames // 2, frames // 2 + 60))
    for old in (base + ".log", base + ".bmp", base + ".png"):
        if os.path.exists(old):
            os.remove(old)
    saves = os.path.join(out, "saves%03d" % i)
    os.makedirs(saves, exist_ok=True)
    env = dict(os.environ, SWFX_LOG=base + ".log", SWFX_SCRIPT=base + ".txt")
    try:
        code = subprocess.run([os.path.join(game, "swfx.exe"), "--hidden", "--frames", str(frames), "--saves", saves,
                               "--capture", base + ".bmp", "--", path.replace(os.sep, "/")],
                              env=env, cwd=game, timeout=90, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
    except subprocess.TimeoutExpired:
        code = "hang"
    shutil.rmtree(saves, ignore_errors=True)
    if os.path.exists(base + ".bmp"):
        Image.open(base + ".bmp").convert("RGB").save(base + ".png")
        os.remove(base + ".bmp")
    log = open(base + ".log", errors="replace").read() if os.path.exists(base + ".log") else ""
    crash = re.findall(r"^\[crash\] +(.*)$", log, re.M)
    errors = [re.sub(r"0x[0-9A-Fa-f]+|\d+", "#", m) for m in re.findall(r"^\[swf\] (error.*|.*not (?:supported|implemented).*|.*todo.*|unknown.*)$", log, re.M | re.I)]
    if code == "hang":
        kind = "hang"
    elif crash or code != 0:
        kind = "crash"
    elif "cannot load" in log:
        kind = "load failed"
    else:
        kind = "ran"
    return i, path, kind, crash, set(errors), log


with concurrent.futures.ThreadPoolExecutor(4) as pool:
    results = list(pool.map(run, enumerate(files)))

kinds = collections.Counter(r[2] for r in results)
where = collections.Counter()
for r in results:
    if r[2] == "crash":
        named = [c.strip() for c in r[3][1:] if ".cpp" in c or ".h:" in c]
        where[" <- ".join(named[:2]) or (r[3][0] if r[3] else "no report")] += 1
errors = collections.Counter(e for r in results for e in r[4])
with open(os.path.join(out, "report.txt"), "w", encoding="utf-8") as f:
    f.write("%d movies: %s\n\nCrash sites:\n" % (len(results), dict(kinds)))
    f.writelines("%4d  %s\n" % (n, k) for k, n in where.most_common(25))
    f.write("\nMost common errors (movies affected):\n")
    f.writelines("%4d  %s\n" % (n, k[:150]) for k, n in errors.most_common(25))
    f.write("\n")
    f.writelines("%03d %-11s %s\n" % (r[0], r[2], r[1]) for r in results)
print(open(os.path.join(out, "report.txt"), encoding="utf-8").read().split("\n000 ")[0].encode("ascii", "replace").decode())
