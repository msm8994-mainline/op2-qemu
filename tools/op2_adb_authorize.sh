#!/bin/sh
# Turn USB debugging on in an eMMC overlay and authorize this computer's adb
# key, i.e. leave /data the way Settings > Developer options > USB debugging
# and "Always allow from this computer" do on the phone:
#
#   /data/property/persist.sys.usb.config = "mtp,adb"     (root 0600)
#   /data/misc/adb/adb_keys += ~/.android/adbkey.pub       (system:shell 0640)
#
# with their SELinux labels (property_data_file, adb_keys_file), so it also
# works on a /data that has booted before (init only relabels /data on its
# first boot).  The files go into the userdata partition of a qcow2 overlay
# through qemu-storage-daemon's FUSE export and debugfs; the pristine raw
# image is never touched, and QEMU must not be running on the overlay.
#
# Usage: tools/op2_adb_authorize.sh emmc.qcow2 [adbkey.pub]
set -e
Q=$1
KEY=${2:-$HOME/.android/adbkey.pub}
[ -f "$Q" ] || { echo "usage: $0 emmc.qcow2 [adbkey.pub]" >&2; exit 1; }
qemu-img info "$Q" | grep -q '^file format: qcow2' ||
    { echo "$Q is not a qcow2 overlay" >&2; exit 1; }
[ -f "$KEY" ] || { echo "no adb key $KEY (run 'adb start-server' once)" >&2; exit 1; }

# userdata: LBA 6815744, 115326943 sectors, after the 12 MiB of boot1,
# boot2 and RPMB that QEMU's eMMC puts ahead of the user area
OFF=$(( (12 << 20) + 6815744 * 512 ))
SIZE=$(( 115326943 * 512 ))

D=$(cd "$(dirname "$Q")" && pwd)/.adbauth.$$
mkdir "$D"
MNT=$D/userdata
touch "$MNT"
cleanup() {
    [ -f "$D/pid" ] && kill "$(cat "$D/pid")" 2>/dev/null
    sleep 1
    fusermount3 -u "$MNT" 2>/dev/null || true
    rm -rf "$D"
}
trap cleanup EXIT

qemu-storage-daemon \
    --blockdev driver=file,node-name=f,filename="$Q" \
    --blockdev driver=qcow2,node-name=q,file=f \
    --blockdev driver=raw,node-name=data,file=q,offset=$OFF,size=$SIZE \
    --export type=fuse,id=e,node-name=data,mountpoint="$MNT",writable=on,allow-other=off \
    --pidfile "$D/pid" --daemonize

# replay the journal of a run that was killed
e2fsck -p "$MNT" >/dev/null 2>&1 || [ $? -lt 4 ]

printf 'mtp,adb' > "$D/usbcfg"
printf 'u:object_r:property_data_file:s0\0' > "$D/l_prop"
printf 'u:object_r:adb_keys_file:s0\0' > "$D/l_adb"
printf 'u:object_r:system_data_file:s0\0' > "$D/l_sys"

debugfs -R "dump misc/adb/adb_keys $D/keys" "$MNT" >/dev/null 2>&1 || true
touch "$D/keys"
grep -qxF "$(cat "$KEY")" "$D/keys" || printf '%s\n' "$(cat "$KEY")" >> "$D/keys"

# mkdir fails harmlessly where the directory exists; sif/ea_set redo the
# owner, mode and label either way
debugfs -w -f - "$MNT" >"$D/log" 2>&1 <<EOF
mkdir property
sif property uid 0
sif property gid 0
sif property mode 040700
ea_set -f $D/l_prop property security.selinux
rm property/persist.sys.usb.config
write $D/usbcfg property/persist.sys.usb.config
sif property/persist.sys.usb.config uid 0
sif property/persist.sys.usb.config gid 0
sif property/persist.sys.usb.config mode 0100600
ea_set -f $D/l_prop property/persist.sys.usb.config security.selinux
mkdir misc
ea_set -f $D/l_sys misc security.selinux
mkdir misc/adb
sif misc/adb uid 1000
sif misc/adb gid 2000
sif misc/adb mode 042750
ea_set -f $D/l_adb misc/adb security.selinux
rm misc/adb/adb_keys
write $D/keys misc/adb/adb_keys
sif misc/adb/adb_keys uid 1000
sif misc/adb/adb_keys gid 2000
sif misc/adb/adb_keys mode 0100640
ea_set -f $D/l_adb misc/adb/adb_keys security.selinux
EOF

echo "persist.sys.usb.config: $(debugfs -R 'cat property/persist.sys.usb.config' "$MNT" 2>/dev/null)"
echo "adb_keys: $(debugfs -R 'cat misc/adb/adb_keys' "$MNT" 2>/dev/null | grep -c .) key(s)"
