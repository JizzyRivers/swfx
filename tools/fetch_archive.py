# SPDX-License-Identifier: GPL-3.0-only
# Copies an open web directory of .swf files (nginx-style index) to a local folder. Safe to stop and rerun.
#   python -I tools/fetch_archive.py https://example.com/swf/ SwfArchive
import concurrent.futures, html, os, re, sys, time, urllib.parse, urllib.request

WORKERS = 3     # be gentle with someone else's server
ROW = re.compile(r'<a href="([^"]+)">.*?</a>\s+\S+ \S+\s+(\d+|-)')


def get(url, timeout=60):
    return urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "swfx-fetch/1.0"}), timeout=timeout)


def safe_name(name):
    """a single Windows file name, or None"""
    name = re.sub(r'[<>:"/\\|?*\x00-\x1f]', "_", name).strip().rstrip(". ")
    if not name or name in (".", ".."):
        return None
    if re.match(r"(?i)^(con|prn|aux|nul|com\d|lpt\d)(\.|$)", name):
        name = "_" + name
    stem, ext = os.path.splitext(name)
    return stem[:120] + ext


def walk(url, parts=()):
    page = get(url).read().decode("utf-8", "replace")
    folders = []
    for href, size in ROW.findall(page):
        href = html.unescape(href)
        name = urllib.parse.unquote(href.rstrip("/"))
        local = safe_name(name)
        if "/" in name or local is None or len(parts) > 4:
            continue
        if size == "-":
            folders.append((urllib.parse.urljoin(url, href), parts + (local,)))
        elif name.lower().endswith(".swf"):
            yield urllib.parse.urljoin(url, href), parts + (local,), int(size)
    for sub, p in folders:
        yield from walk(sub, p)


def fetch(job, root):
    url, parts, size = job
    path = os.path.join(root, *parts)
    if os.path.exists(path) and os.path.getsize(path) == size:
        return "had", 0
    os.makedirs(os.path.dirname(path), exist_ok=True)
    for attempt in range(3):
        try:
            with get(url) as r, open(path + ".part", "wb") as f:
                while True:
                    block = r.read(1 << 16)
                    if not block:
                        break
                    f.write(block)
            with open(path + ".part", "rb") as f:
                magic = f.read(3)
            if os.path.getsize(path + ".part") != size or magic not in (b"FWS", b"CWS", b"ZWS"):
                raise OSError("wrong size or not a SWF")
            os.replace(path + ".part", path)
            return "new", size
        except Exception as e:  # noqa: BLE001 - log it and carry on with the rest
            error = e
            time.sleep(2 + attempt * 5)
    if os.path.exists(path + ".part"):
        os.remove(path + ".part")
    return "failed: %s (%s)" % ("/".join(parts), error), 0


def main():
    base, root = sys.argv[1], os.path.abspath(sys.argv[2])
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    jobs = list(walk(base if base.endswith("/") else base + "/"))
    jobs.sort(key=lambda j: len(j[1]) == 1)     # the named folders before the loose files
    total = sum(j[2] for j in jobs)
    print("%d files, %.1f GB" % (len(jobs), total / 1e9), flush=True)
    start, done, got, failed = time.time(), 0, 0, 0
    with concurrent.futures.ThreadPoolExecutor(WORKERS) as pool:
        for result, n in pool.map(lambda j: fetch(j, root), jobs):
            done += 1
            got += n
            if result.startswith("failed"):
                failed += 1
                print(result, flush=True)
            if done % 100 == 0 or done == len(jobs):
                print("%d/%d files, %.2f GB fetched, %.1f MB/s, %d failed"
                      % (done, len(jobs), got / 1e9, got / 1e6 / max(1, time.time() - start), failed), flush=True)


main()
