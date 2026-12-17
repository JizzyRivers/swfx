# SPDX-License-Identifier: GPL-3.0-only
# Pulls every .swf out of the Flashpoint Ultimate zips, including the zips nested inside GameData.
#   python3 -I flashpoint_swf.py <14_packed folder> <output folder>
# Htdocs_*.zip      -> <out>/htdocs/<domain>/<path>.swf
# GameData_*.zip    -> <out>/gamedata/<game id>/<path>.swf   (game id = nested zip name, content/ stripped)
# Resumable: a file that already exists with the same size is skipped. Progress goes to stdout.
import os, sys, zipfile, time

src, out = sys.argv[1], sys.argv[2]


def safe(parts):
    parts = [p for p in parts if p not in ("", ".", "..")]
    return os.path.join(*parts) if parts else None


def put(zf, info, dest):
    if os.path.exists(dest) and os.path.getsize(dest) == info.file_size:
        return 0
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + ".part"
    with zf.open(info) as a, open(tmp, "wb") as b:
        while True:
            c = a.read(1 << 20)
            if not c:
                break
            b.write(c)
    os.replace(tmp, dest)
    return 1


def is_swf(n):
    return n.lower().endswith(".swf")


total = 0
names = sorted(os.listdir(src), key=lambda n: (not n.startswith("Htdocs"), len(n), n))
for name in names:
    if not (name.startswith("Htdocs_") or name.startswith("GameData_")) or not name.endswith(".zip"):
        continue
    t0, n = time.time(), 0
    try:
        z = zipfile.ZipFile(os.path.join(src, name))
    except Exception as e:
        print("FAILED to open", name, e, flush=True)
        continue
    if name.startswith("Htdocs_"):
        pre = "Flashpoint Ultimate/Legacy/htdocs/"
        for i in z.infolist():
            if i.is_dir() or not is_swf(i.filename) or not i.filename.startswith(pre):
                continue
            d = safe(i.filename[len(pre):].split("/"))
            if d:
                try:
                    n += put(z, i, os.path.join(out, "htdocs", d))
                except Exception as e:
                    print("  skip", i.filename, e, flush=True)
    else:
        for i in z.infolist():
            if i.is_dir() or not i.filename.lower().endswith(".zip"):
                continue
            gid = os.path.basename(i.filename)[:-4]
            try:
                with z.open(i) as f:
                    g = zipfile.ZipFile(f)
                    for j in g.infolist():
                        if j.is_dir() or not is_swf(j.filename):
                            continue
                        p = j.filename.split("/")
                        if p[0] == "content":
                            p = p[1:]
                        d = safe(p)
                        if d:
                            n += put(g, j, os.path.join(out, "gamedata", gid, d))
            except Exception as e:
                print("  skip", i.filename, e, flush=True)
    total += n
    print("%s: %d swf in %ds (total %d)" % (name, n, time.time() - t0, total), flush=True)
print("DONE", total, flush=True)
