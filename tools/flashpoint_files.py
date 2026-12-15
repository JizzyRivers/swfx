# SPDX-License-Identifier: GPL-3.0-only
# Works from a .torrent without BitTorrent.
#   python3 -I flashpoint_files.py list  file.torrent            aria2 input list, from the torrent's web mirror
#   python3 -I flashpoint_files.py check file.torrent folder     verify the downloaded files against its SHA-1 pieces
import hashlib, os, sys


def decode(d, i):
    c = d[i:i + 1]
    if c == b"i":
        j = d.index(b"e", i)
        return int(d[i + 1:j]), j + 1
    if c in (b"l", b"d"):
        i += 1
        out = []
        while d[i:i + 1] != b"e":
            v, i = decode(d, i)
            out.append(v)
        return (out if c == b"l" else dict(zip(out[::2], out[1::2]))), i + 1
    j = d.index(b":", i)
    n = int(d[i:j])
    return d[j + 1:j + 1 + n], j + 1 + n


mode = sys.argv[1]
torrent = decode(open(sys.argv[2], "rb").read(), 0)[0]
info = torrent[b"info"]
files = []
for f in info[b"files"]:
    parts = [p.decode() for p in f[b"path"]]
    if any(p in ("", ".", "..") or "/" in p or "\\" in p for p in parts):
        sys.exit("unsafe file name in torrent")
    files.append(("/".join(parts), f[b"length"]))

if mode == "list":
    mirror = torrent[b"url-list"]
    mirror = (mirror if isinstance(mirror, list) else [mirror])[0].decode() + info[b"name"].decode() + "/"
    for name, _ in files:
        print("%s%s\n  out=%s" % (mirror, name, name))
else:
    root, size, hashes = sys.argv[3], info[b"piece length"], info[b"pieces"]
    buf, piece, bad = bytearray(), 0, set()
    touching = set()

    def flush(block):
        global piece
        if hashlib.sha1(block).digest() != hashes[piece * 20:piece * 20 + 20]:
            bad.update(touching)
        piece += 1
        if piece % 1000 == 0:
            print("checked %.0f GB, %d bad files" % (piece * size / 1e9, len(bad)), flush=True)

    for name, length in files:
        path = os.path.join(root, name)
        have = os.path.getsize(path) if os.path.isfile(path) else -1
        if have != length:
            bad.add(name)
        left = length
        f = open(path, "rb") if have >= 0 else None
        while left:
            want = min(left, size - len(buf))
            data = f.read(want) if f else b""
            data += b"\0" * (want - len(data))
            buf += data
            touching.add(name)
            left -= want
            if len(buf) == size:
                flush(bytes(buf))
                buf.clear()
                touching = {name} if left else set()
        if f:
            f.close()
    if buf:
        flush(bytes(buf))
    for name in sorted(bad):
        print("BAD: " + name)
    print("check finished: %d of %d files good" % (len(files) - len(bad), len(files)))
    sys.exit(1 if bad else 0)
