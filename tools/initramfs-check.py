#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""initramfs-check.py IMAGE SYSTEM_MAP BINARY [CPIO_LIST]

Checks the initramfs that the kernel build linked into IMAGE, from the Image's own bytes:
  - finds the archive between __irf_start and __irf_end (System.map; the arm64 Image starts at
    _text, so a symbol's file offset is its address minus _text's)
  - gunzips it and parses the newc cpio
  - /init must be a regular file, mode 0755, owner 0:0, byte-identical to BINARY
  - every member must carry the same mtime (Kbuild's gen_init_cpio -t: a reproducible archive)
  - with CPIO_LIST (usr/gen_init_cpio format): the members are exactly the list's entries, with
    the same type, mode, owner and device numbers
Prints one line per finding; exit 0 when everything holds, 1 otherwise, 2 on usage errors.
Runs anywhere with Python 3; no kernel tools needed.
"""
import hashlib
import sys
import zlib


def symbols(path):
    want = {"_text", "__irf_start", "__irf_end"}
    found = {}
    with open(path) as f:
        for line in f:
            parts = line.split()
            if len(parts) == 3 and parts[2] in want:
                found[parts[2]] = int(parts[0], 16)
    missing = want - set(found)
    if missing:
        raise SystemExit(f"initramfs-check: {path} lacks {' '.join(sorted(missing))} (no built-in initramfs?)")
    return found


def parse_newc(data):
    members = []
    pos = 0
    while True:
        if data[pos:pos + 6] != b"070701":
            raise ValueError(f"no newc header at cpio offset {pos}")
        f = [int(data[pos + 6 + 8 * i:pos + 14 + 8 * i], 16) for i in range(13)]
        ino, mode, uid, gid, nlink, mtime, size, dmaj, dmin, rmaj, rmin, namesize, check = f
        name_start = pos + 110
        name = data[name_start:name_start + namesize - 1].decode()
        body = (name_start + namesize + 3) & ~3
        content = data[body:body + size]
        pos = (body + size + 3) & ~3
        if name == "TRAILER!!!":
            return members, pos
        members.append({"name": name, "mode": mode, "uid": uid, "gid": gid, "mtime": mtime,
                        "rdev": (rmaj, rmin), "data": content})


def parse_list(path):
    entries = {}
    with open(path) as f:
        for line in f:
            w = line.split()
            if not w or w[0].startswith("#"):
                continue
            if w[0] == "dir":
                name, mode, uid, gid, rdev, ftype = w[1], int(w[2], 8), int(w[3]), int(w[4]), (0, 0), 0o040000
            elif w[0] == "nod":
                name, mode, uid, gid = w[1], int(w[2], 8), int(w[3]), int(w[4])
                ftype = 0o020000 if w[5] == "c" else 0o060000
                rdev = (int(w[6]), int(w[7]))
            elif w[0] == "file":
                name, mode, uid, gid, rdev, ftype = w[1], int(w[3], 8), int(w[4]), int(w[5]), (0, 0), 0o100000
            else:
                raise SystemExit(f"initramfs-check: {path}: unsupported entry type {w[0]}")
            entries[name.lstrip("/")] = (ftype | mode, uid, gid, rdev)
    return entries


def main(argv):
    if len(argv) not in (4, 5):
        sys.stderr.write(__doc__ or "usage: initramfs-check.py IMAGE SYSTEM_MAP BINARY [CPIO_LIST]\n")
        return 2
    image_path, map_path, binary_path = argv[1:4]
    list_path = argv[4] if len(argv) == 5 else None
    bad = 0

    def fail(msg):
        nonlocal bad
        bad = 1
        print(f"initramfs-check: FAIL {msg}")

    sym = symbols(map_path)
    start = sym["__irf_start"] - sym["_text"]
    end = sym["__irf_end"] - sym["_text"]
    image = open(image_path, "rb").read()
    if not 0 < start < end <= len(image):
        print(f"initramfs-check: FAIL __irf_start/__irf_end (0x{start:x}..0x{end:x}) are not inside the Image ({len(image)} bytes)")
        return 1
    blob = image[start:end]
    if blob[:2] != b"\x1f\x8b":
        print(f"initramfs-check: FAIL the archive at Image offset 0x{start:x} is not gzip (starts {blob[:4].hex()})")
        return 1
    d = zlib.decompressobj(16 + zlib.MAX_WBITS)
    cpio = d.decompress(blob) + d.flush()
    trailing = len(d.unused_data)
    members, used = parse_newc(cpio)
    print(f"initramfs-check: archive at Image offset 0x{start:x}: {len(blob)} bytes gzip"
          f"{f' (+{trailing} bytes after the gzip stream)' if trailing else ''}, cpio {len(cpio)} bytes, {len(members)} members")

    binary = open(binary_path, "rb").read()
    init = [m for m in members if m["name"] == "init"]
    if len(init) != 1:
        fail(f"{len(init)} members named init")
    else:
        m = init[0]
        if m["mode"] != 0o100755 or m["uid"] != 0 or m["gid"] != 0:
            fail(f"/init mode {oct(m['mode'])} owner {m['uid']}:{m['gid']}, want 0100755 0:0")
        if m["data"] != binary:
            fail(f"/init ({len(m['data'])} bytes, sha256 {hashlib.sha256(m['data']).hexdigest()[:16]}) differs from "
                 f"{binary_path} ({len(binary)} bytes, sha256 {hashlib.sha256(binary).hexdigest()[:16]})")
        else:
            print(f"initramfs-check: /init is byte-identical to {binary_path} ({len(binary)} bytes, sha256 {hashlib.sha256(binary).hexdigest()})")

    mtimes = sorted({m["mtime"] for m in members})
    if len(mtimes) != 1:
        fail(f"members carry {len(mtimes)} different mtimes {mtimes} (not reproducible)")
    else:
        print(f"initramfs-check: every member has mtime {mtimes[0]}")

    if list_path:
        want = parse_list(list_path)
        have = {m["name"]: (m["mode"], m["uid"], m["gid"], m["rdev"]) for m in members}
        for name in sorted(set(want) | set(have)):
            if name not in have:
                fail(f"{name} is in the list but not in the archive")
            elif name not in want:
                fail(f"{name} is in the archive but not in the list")
            elif have[name] != want[name]:
                fail(f"{name}: archive {have[name]}, list {want[name]}")
        if not bad:
            print(f"initramfs-check: the members are exactly the {len(want)} entries of {list_path}")
    return bad


if __name__ == "__main__":
    sys.exit(main(sys.argv))
