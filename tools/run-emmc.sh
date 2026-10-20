#!/bin/sh
# Boot from images/emmc.img the way the phone does (boot.img from the eMMC's
# boot partition), serial console on uart.log.
# Usage: tools/run-emmc.sh [seconds]   (QEMU, RUNDIR, APPEND, QEMU_EXTRA as
# for run-dev.sh; EMMC=path picks another image, ADB_PORT=n bridges adb)
TOP=$(cd "$(dirname "$0")/.." && pwd)
QEMU=${QEMU:-$TOP/src/qemu/build/qemu-system-aarch64}
RUNDIR=${RUNDIR:-$TOP/images}
# images/emmc.img is the pristine image (read only); runs write to a qcow2
# overlay on it (EMMC=... picks another image, raw or qcow2)
EMMC=${EMMC:-$TOP/images/emmc-main.qcow2}
case "$EMMC" in *.qcow2) FMT=qcow2 ;; *) FMT=raw ;; esac
# relative paths are the caller's
EMMC=$(realpath "$EMMC")
[ -n "$KERNEL" ] && KERNEL=$(realpath "$KERNEL")
cd "$RUNDIR" || exit 1
[ -d pmic ] || ln -s "$TOP/images/pmic" pmic
rm -f uart.log qemu.log serial.sock qmp.sock
# BOOTLOADER=lk runs the eMMC's aboot (LK) as on the phone (default: none,
# the machine does LK's hand-off itself)
# KERNEL=boot.img boots that instead of the eMMC's boot partition
[ -n "$KERNEL" ] && QEMU_EXTRA="-kernel $KERNEL $QEMU_EXTRA"
# ADB_PORT=n bridges the phone's USB adb interface to 127.0.0.1:n
# ("adb connect 127.0.0.1:n"; see docs/usb.md)
[ -n "$ADB_PORT" ] && QEMU_EXTRA="-chardev socket,id=adb,host=127.0.0.1,port=$ADB_PORT,server=on,wait=off,nodelay=on -global msm-dwc3.adb=adb $QEMU_EXTRA"
# QEMU option values escape commas by doubling them
CMDLINE=$(printf '%s' "earlyprintk=msm_hsl_uart,0xf991e000 console=ttyHSL0,115200,n8 $APPEND" | sed 's/,/,,/g')
exec timeout "${1:-60}" "$QEMU" \
    -M "oneplus2,bootloader=${BOOTLOADER:-none},cmdline=$CMDLINE" \
    -drive if=sd,format=$FMT,file="$EMMC" \
    -display none -chardev socket,id=ser0,path=serial.sock,server=on,wait=off,logfile=uart.log \
    -serial chardev:ser0 -monitor none -qmp unix:qmp.sock,server=on,wait=off \
    -d ${QEMU_LOG:-guest_errors} -D qemu.log $QEMU_EXTRA
