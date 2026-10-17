#!/bin/sh
# Boot from images/emmc.img the way the phone does (boot.img from the eMMC's
# boot partition), serial console on uart.log.
# Usage: tools/run-emmc.sh [seconds]   (QEMU, RUNDIR, APPEND, QEMU_EXTRA as
# for run-dev.sh; EMMC=path picks another image)
TOP=$(cd "$(dirname "$0")/.." && pwd)
QEMU=${QEMU:-$TOP/src/qemu/build/qemu-system-aarch64}
RUNDIR=${RUNDIR:-$TOP/images}
EMMC=${EMMC:-$TOP/images/emmc.img}
cd "$RUNDIR" || exit 1
[ -d pmic ] || ln -s "$TOP/images/pmic" pmic
rm -f uart.log qemu.log
# QEMU option values escape commas by doubling them
CMDLINE=$(printf '%s' "earlyprintk=msm_hsl_uart,0xf991e000 console=ttyHSL0,115200,n8 $APPEND" | sed 's/,/,,/g')
exec timeout "${1:-60}" "$QEMU" \
    -M "oneplus2,cmdline=$CMDLINE" \
    -drive if=sd,format=raw,file="$EMMC" \
    -display none -serial file:uart.log -monitor none -qmp unix:qmp.sock,server=on,wait=off \
    -d guest_errors,unimp -D qemu.log $QEMU_EXTRA
