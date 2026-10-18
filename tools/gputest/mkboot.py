#!/usr/bin/env python3
"""Repack an Android boot.img with the kernel (and appended DTBs) of
another one and a ramdisk made from a directory.

    mkboot.py BASE.img ROOTDIR OUT.img

The ramdisk is a gzipped newc cpio of ROOTDIR (owner root, modes and
symlinks kept)."""
import gzip
import io
import os
import stat
import struct
import sys


def cpio_newc(root):
    out = io.BytesIO()
    ino = 300000

    def entry(name, mode, data=b"", nlink=1):
        nonlocal ino
        ino += 1
        nb = name.encode() + b"\0"
        hdr = b"070701" + b"".join(b"%08X" % v for v in (
            ino, mode, 0, 0, nlink, 0, len(data), 0, 0, 0, 0, len(nb), 0))
        out.write(hdr + nb)
        out.write(b"\0" * ((4 - (len(hdr) + len(nb)) % 4) % 4))
        out.write(data)
        out.write(b"\0" * ((4 - len(data) % 4) % 4))

    for dirpath, dirnames, filenames in os.walk(root):
        dirnames.sort()
        rel = os.path.relpath(dirpath, root)
        if rel != ".":
            entry(rel, stat.S_IFDIR | 0o755, nlink=2)
        for f in sorted(filenames) + sorted(d for d in dirnames
                                            if os.path.islink(
                                                os.path.join(dirpath, d))):
            p = os.path.join(dirpath, f)
            name = os.path.normpath(os.path.join(rel, f))
            st = os.lstat(p)
            if stat.S_ISLNK(st.st_mode):
                entry(name, stat.S_IFLNK | 0o777, os.readlink(p).encode())
            elif stat.S_ISREG(st.st_mode):
                with open(p, "rb") as fh:
                    entry(name, stat.S_IFREG | (st.st_mode & 0o7777),
                          fh.read())
    entry("TRAILER!!!", 0)
    return out.getvalue()


def main():
    base, root, outp = sys.argv[1:4]
    b = open(base, "rb").read()
    assert b[:8] == b"ANDROID!"
    ksize, kaddr, rsize, raddr, ssize, saddr, tags, page, dtsize = \
        struct.unpack_from("<9I", b, 8)
    kernel = b[page:page + ksize]
    ramdisk = gzip.compress(cpio_newc(root), 6)
    hdr = bytearray(b[:page])
    struct.pack_into("<I", hdr, 16, len(ramdisk))
    struct.pack_into("<I", hdr, 24, 0)      # no second stage
    struct.pack_into("<I", hdr, 40, 0)      # no separate DT
    pad = lambda n: b"\0" * ((page - n % page) % page)
    with open(outp, "wb") as f:
        f.write(hdr)
        f.write(kernel + pad(len(kernel)))
        f.write(ramdisk + pad(len(ramdisk)))
    print("%s: kernel %d, ramdisk %d bytes" % (outp, len(kernel),
                                               len(ramdisk)))


if __name__ == "__main__":
    main()
