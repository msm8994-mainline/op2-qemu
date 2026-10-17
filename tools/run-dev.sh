#!/bin/sh
# Development boot: boot.img given directly, serial console on uart.log.
# Usage: tools/run-dev.sh [boot.img] [seconds]
#   QEMU=path      the qemu-system-aarch64 to run (default: src/qemu/build)
#   RUNDIR=dir     where uart.log / qemu.log go and pmic/ is (default: images)
#   APPEND, QEMU_EXTRA  extra kernel command line / QEMU options
#   QEMU_LOG       -d items (default guest_errors; unimp logs unmodelled MMIO)
TOP=$(cd "$(dirname "$0")/.." && pwd)
QEMU=${QEMU:-$TOP/src/qemu/build/qemu-system-aarch64}
RUNDIR=${RUNDIR:-$TOP/images}
cd "$RUNDIR" || exit 1
IMG=${1:-$TOP/images/boot-stock.img}
T=${2:-40}
[ -d pmic ] || ln -s "$TOP/images/pmic" pmic
rm -f uart.log qemu.log
exec timeout "$T" "$QEMU" -M oneplus2 \
    -kernel "$IMG" \
    -append "earlyprintk=msm_hsl_uart,0xf991e000 console=ttyHSL0,115200,n8 $APPEND" \
    -display none -serial file:uart.log -monitor none -qmp unix:qmp.sock,server=on,wait=off \
    -d ${QEMU_LOG:-guest_errors} -D qemu.log $QEMU_EXTRA
