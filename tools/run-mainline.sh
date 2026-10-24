#!/bin/sh
# Boot a mainline kernel on -M oneplus2 (docs/mainline.md).
# Usage: tools/run-mainline.sh boot.img [seconds]
#   boot.img: an Android boot image (Image.gz-dtb + ramdisk) as LK takes it;
#   the machine does LK's hand-off (BOOTLOADER=lk runs the eMMC's real LK,
#   which then boots the eMMC's boot partition instead).
# EMMC (default images/emmc-mainline.qcow2, created on images/emmc.img if
# missing), RUNDIR (default images/mainline), ADB_PORT, APPEND, QEMU_LOG,
# QEMU_EXTRA as for run-emmc.sh.  Serial console on $RUNDIR/uart.log and
# $RUNDIR/serial.sock, QMP on $RUNDIR/qmp.sock.
TOP=$(cd "$(dirname "$0")/.." && pwd)
QEMU=${QEMU:-$TOP/src/qemu/build/qemu-system-aarch64}
RUNDIR=${RUNDIR:-$TOP/images/mainline}
BOOTIMG=$(realpath "$1")
EMMC=${EMMC:-$TOP/images/emmc-mainline.qcow2}
[ -f "$EMMC" ] || qemu-img create -q -f qcow2 -b "$TOP/images/emmc.img" \
    -F raw "$EMMC" || exit 1
EMMC=$(realpath "$EMMC")
case "$EMMC" in *.qcow2) FMT=qcow2 ;; *) FMT=raw ;; esac
mkdir -p "$RUNDIR" && cd "$RUNDIR" || exit 1
[ -e pmic ] || ln -s "$TOP/images/pmic" pmic
rm -f uart.log qemu.log serial.sock qmp.sock
[ -n "$ADB_PORT" ] && QEMU_EXTRA="-chardev socket,id=adb,host=127.0.0.1,port=$ADB_PORT,server=on,wait=off,nodelay=on -global msm-dwc3.adb=adb $QEMU_EXTRA"
# QEMU option values escape commas by doubling them
CMDLINE=$(printf '%s' "earlycon=msm_serial_dm,0xf991e000 console=ttyMSM0,115200n8 $APPEND" | sed 's/,/,,/g')
# the machine runs aboot only without -kernel: then boot.img is not used
[ "${BOOTLOADER:-none}" = lk ] && KERNEL= || KERNEL="-kernel $BOOTIMG"
exec timeout "${2:-120}" "$QEMU" \
    -M "oneplus2,bootloader=${BOOTLOADER:-none},cmdline=$CMDLINE" \
    $KERNEL \
    -drive if=sd,format=$FMT,file="$EMMC" \
    -display none -chardev socket,id=ser0,path=serial.sock,server=on,wait=off,logfile=uart.log \
    -serial chardev:ser0 -monitor none -qmp unix:qmp.sock,server=on,wait=off \
    -d ${QEMU_LOG:-guest_errors,unimp} -D qemu.log $QEMU_EXTRA
