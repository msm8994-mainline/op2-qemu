#!/bin/sh
# An eMMC image for LineageOS on a mainline kernel (docs/mainline.md): the
# OnePlus 2's GPT and stock firmware partitions from the OxygenOS OTA, the
# phone's EFS if present (op2-src/phone/parts, never committed), and the
# LineageOS boot, recovery and system images (system unsparsed).
# Usage: tools/op2_lineage_emmc.sh <dir with boot.img recovery.img system.raw> [out]
# Then: qemu-img create -f qcow2 -b <out> -F raw <overlay.qcow2>
set -e
TOP=$(cd "$(dirname "$0")/.." && pwd)
IN=$(realpath "$1")
OUT=${2:-$TOP/images/emmc-lineage.img}
OTA=${OTA:-$HOME/Downloads/OnePlus2Oxygen_14_OTA_032_all_1710240102.zip}
EFS=${EFS:-$HOME/clones/op2-src/phone/parts}
[ -d "$EFS" ] && EFSARG="--efs $EFS"
rm -f "$OUT"
python3 "$TOP/tools/op2_mkemmc.py" --ota "$OTA" -o "$OUT" $EFSARG \
    --part boot="$IN/boot.img" \
    --part recovery="$IN/recovery.img" \
    --part system="$IN/system.raw"
chmod a-w "$OUT"
