#!/bin/sh
# Build the GPU test boot image: the stock kernel with an initramfs whose
# init is kgsltest (plus the CP microcode): KGSL without Android userspace.
#   WORK=dir     where to build (default: wt/gpu-work)
#   SYSTEM=img   the system partition image (for the firmware and blobs)
set -e
TOP=$(cd "$(dirname "$0")/../.." && pwd)
SRC=$TOP/tools/gputest
WORK=${WORK:-$TOP/wt/gpu-work}
SYSTEM=${SYSTEM:-$WORK/system.img}
ROOT=$WORK/rootfs
rm -rf "$ROOT"
mkdir -p "$ROOT/lib/firmware"
aarch64-linux-gnu-gcc -static -O2 -Wall -o "$ROOT/kgsltest" "$SRC/kgsltest.c"
# the CP microcode: from FW (a directory) or the system image
FW=${FW:-$WORK/fw}
for f in a420_pm4.fw a420_pfp.fw; do
    if [ -f "$FW/$f" ]; then
        cp "$FW/$f" "$ROOT/lib/firmware/$f"
    else
        debugfs -R "dump /etc/firmware/$f $ROOT/lib/firmware/$f" "$SYSTEM"
    fi
done
python3 "$SRC/mkboot.py" "$TOP/images/boot-stock.img" "$ROOT" \
    "$WORK/boot-gpu.img"
