#!/usr/bin/env python3
"""Convert an SPMI debugfs register dump (lines "SAAAA b0 b1 ... b15",
20-bit address) into one 64 KiB image per slave id, and list the QPNP
peripherals found in it.

Usage: pmic_dump2bin.py DUMP.txt OUTDIR
"""
import os
import sys

dump, outdir = sys.argv[1:3]
img = {}
for line in open(dump):
    f = line.split()
    if len(f) < 2:
        continue
    a = int(f[0], 16)
    sid, off = a >> 16, a & 0xffff
    b = img.setdefault(sid, bytearray(0x10000))
    for i, x in enumerate(f[1:]):
        b[off + i] = int(x, 16)
os.makedirs(outdir, exist_ok=True)
for sid, b in sorted(img.items()):
    open(os.path.join(outdir, f'sid{sid}.bin'), 'wb').write(b)
    for p in range(256):
        r = b[p * 256:(p + 1) * 256]
        if len(set(r)) == 1:
            continue
        # absent peripherals read as zeros, or (PMI8994) as one repeated byte
        if r[4] == 0 or len(set(r[0:6])) == 1:
            continue
        print(f'sid{sid} 0x{p:02x}00 type 0x{r[4]:02x} subtype 0x{r[5]:02x} '
              f'rev {r[0]:02x} {r[1]:02x} {r[2]:02x} {r[3]:02x}')
