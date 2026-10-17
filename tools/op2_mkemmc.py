#!/usr/bin/env python3
"""Build the OnePlus 2's eMMC image for qemu-system-aarch64 -M oneplus2.

The image is what QEMU's eMMC expects: boot1 (4 MiB), boot2 (4 MiB), RPMB
(4 MiB), then the 58.2 GiB user area (122142720 sectors).  The user area
gets the phone's GPT (the partition table of a real OnePlus 2, with fresh
GUIDs) and is filled from a stock OxygenOS OTA the way its updater-script
and a factory flash leave it:

  sbl1, rpm, tz, hyp, pmic, aboot (+ their *bak copies), modem (NON-HLOS),
  bluetooth (BTFM), boot, oem_stanvbk (static_nvbk), system (from
  system.new.dat), and empty ext4 file systems on persist, cache and
  userdata (userdata keeps 16 KiB at its end for the crypto footer).

The file is sparse; unwritten areas read as zeros.

Usage:
  op2_mkemmc.py --ota OnePlus2Oxygen_*.zip -o emmc.img
      [--part NAME=FILE ...]      put FILE into partition NAME
      [--efs DIR]                 modemst1/modemst2/fsg/fsc from DIR
"""
import argparse
import os
import struct
import subprocess
import sys
import uuid
import zipfile
import zlib

SECTOR = 512
BOOT_PART = 4 << 20
RPMB_PART = 4 << 20
USER_OFF = 2 * BOOT_PART + RPMB_PART
USER_SECTORS = 122142720
NENTRIES = 44

# name, first LBA, sectors, attributes, type GUID  (from the phone's GPT)
PARTS = [
    ('modem', 131072, 163840, 1 << 60, 'ebd0a0a2-b9e5-4433-87c0-68b6b72699c7'),
    ('bluetooth', 294912, 2048, 1 << 60, '6cb747f1-c2ef-4092-add0-ca39f79c7af4'),
    ('pmic', 296960, 256, 1 << 60, 'c00eef24-7709-43d6-9799-dd2b411e7a3c'),
    ('pmicbak', 297216, 256, 1 << 60, 'c00eef24-7709-43d6-9799-dd2b411e7a3c'),
    ('limits', 297472, 2, 1 << 60, '10a0c19c-516a-5444-5ce3-664c3226a794'),
    ('DDR', 297474, 2048, 1 << 60, '20a0c19c-286a-42fa-9ce7-f64c3226a794'),
    ('sec', 299522, 256, 1 << 60, '303e6ac3-af15-4c54-9e9b-d9a8fbecf401'),
    ('fsg', 299778, 3072, 1 << 60, '638ff8e2-22c9-e33b-8f5d-0e81686a68cb'),
    ('devinfo', 302850, 2, 1 << 60, '65addcf4-0c5c-4d9a-ac2d-d90b5cbfcd03'),
    ('aboot', 302852, 2048, 1 << 60, '400ffdcd-22e0-47e7-9a23-f16ed9382388'),
    ('abootbak', 304900, 2048, 1 << 60, '400ffdcd-22e0-47e7-9a23-f16ed9382388'),
    ('apdp', 393216, 512, 0, 'e6e98da2-e22a-4d12-ab33-169e7deaa507'),
    ('msadp', 393728, 512, 0, 'ed9e8101-05fa-46b7-82aa-8d58770d200b'),
    ('dpo', 394240, 2, 0, '11406f35-1173-4869-807b-27df71802812'),
    ('fsc', 394242, 2, 0, '57b90a16-22c9-e33b-8f5d-0e81686a68cb'),
    ('ssd', 394244, 16, 0, '2c86e742-745e-4fdd-bfd8-b6a7ac638772'),
    ('modemst1', 394260, 3072, 0, 'ebbeadaf-22c9-e33b-8f5d-0e81686a68cb'),
    ('modemst2', 397332, 3072, 0, '0a288b1f-22c9-e33b-8f5d-0e81686a68cb'),
    ('oem_dycnvbk', 400404, 20480, 0, 'ebbeadae-22c9-e33b-8f5d-0e81686a68cc'),
    ('oem_stanvbk', 420884, 20480, 0, '0a288b1e-22c9-e33b-8f5d-0e81686a68cc'),
    ('param', 441364, 2048, 0, '004a6838-062a-44df-8152-4f340c052255'),
    ('reserve1', 443412, 16192, 0, '004a6838-062a-44df-8152-4f340c052255'),
    ('reserve2', 459604, 32384, 0, '004a6838-062a-44df-8152-4f340c052255'),
    ('LOGO', 491988, 32768, 0, '004a6838-062a-44df-8152-4f340c052256'),
    ('DRIVER', 524756, 65536, 0, '004a6838-062a-44df-8152-4f340c052257'),
    ('sbl1', 590292, 2048, 0, 'dea0ba2c-cbdd-4805-b4f9-f428251c3e98'),
    ('sbl1bak', 592340, 2048, 0, 'dea0ba2c-cbdd-4805-b4f9-f428251c3e98'),
    ('sdi', 594388, 192, 0, 'd4e0d938-b7fa-48c1-9d21-bc5ed5c4b203'),
    ('tz', 594580, 2048, 0, 'a053aa7f-40b8-4b1c-ba08-2f68ac71a4f4'),
    ('tzbak', 596628, 2048, 0, 'a053aa7f-40b8-4b1c-ba08-2f68ac71a4f4'),
    ('rpm', 598676, 1000, 0, '098df793-d712-413d-9d4e-89d711772228'),
    ('rpmbak', 599676, 1000, 0, '098df793-d712-413d-9d4e-89d711772228'),
    ('hyp', 600676, 1024, 0, 'e1a6a689-0c8d-4cc6-b4e8-55a4320fbd8a'),
    ('hypbak', 601700, 1024, 0, 'e1a6a689-0c8d-4cc6-b4e8-55a4320fbd8a'),
    ('boot', 655360, 131072, 1 << 60, '20117f86-e985-4357-b9ee-374bc1d8487d'),
    ('recovery', 786432, 131072, 1 << 60, '9d72d4e4-9958-42da-ac26-bea7a90b0434'),
    ('persist', 917504, 65536, 0, '6c95e238-e343-4ba8-b489-8681ed22ad0b'),
    ('misc', 983040, 2048, 0, '82acc91f-357c-4a68-9c8f-689e1b1a23a1'),
    ('keystore', 985088, 1024, 0, 'de7d4029-0f5b-41c8-ae7e-f6c023a02b33'),
    ('config', 986112, 1024, 0, '91b72d4d-71e0-4cbf-9b8e-236381cff17a'),
    ('cache', 987136, 524288, 0, '5594c694-c871-4b5f-90b1-690a6f68e0f7'),
    ('system', 1572864, 5242880, 1 << 60, '97d7b011-54da-4835-b3c4-917ad6e73d74'),
    ('userdata', 6815744, 115326943, 0, '1b81e7e6-f50d-419b-a739-2aeef8da3335'),
]

# what a stock OTA writes (updater-script), and the factory backups
OTA_FILES = {
    'boot': 'boot.img',
    'modem': 'firmware-update/NON-HLOS.bin',
    'bluetooth': 'firmware-update/BTFM.bin',
    'sbl1': 'firmware-update/sbl1.mbn',
    'sbl1bak': 'firmware-update/sbl1.mbn',
    'aboot': 'firmware-update/emmc_appsboot.mbn',
    'abootbak': 'firmware-update/emmc_appsboot.mbn',
    'rpm': 'firmware-update/rpm.mbn',
    'rpmbak': 'firmware-update/rpm.mbn',
    'tz': 'firmware-update/tz.mbn',
    'tzbak': 'firmware-update/tz.mbn',
    'hyp': 'firmware-update/hyp.mbn',
    'hypbak': 'firmware-update/hyp.mbn',
    'pmic': 'firmware-update/pmic.mbn',
    'pmicbak': 'firmware-update/pmic.mbn',
    'oem_stanvbk': 'RADIO/static_nvbk.bin',
}

EXT4 = {'persist': 0, 'cache': 0, 'userdata': 16 * 1024}


def part(name):
    for p in PARTS:
        if p[0] == name:
            return p
    sys.exit(f'no partition {name}')


def guid_bytes(s):
    return uuid.UUID(s).bytes_le


def write_gpt(f):
    ents = b''
    for name, first, n, attrs, tguid in PARTS:
        ents += struct.pack('<16s16sQQQ72s', guid_bytes(tguid),
                            uuid.uuid4().bytes_le, first, first + n - 1,
                            attrs, name.encode('utf-16-le'))
    ents += b'\0' * (128 * NENTRIES - len(ents))
    ecrc = zlib.crc32(ents)
    disk = uuid.uuid4().bytes_le
    last = USER_SECTORS - 1
    ent_sectors = 128 * NENTRIES // SECTOR + 1

    def header(my, alt, ent_lba):
        h = struct.pack('<8sIIIIQQQQ16sQIII', b'EFI PART', 0x10000, 92, 0, 0,
                        my, alt, 34, last - 33, disk, ent_lba, NENTRIES, 128,
                        ecrc)
        crc = zlib.crc32(h)
        h = h[:16] + struct.pack('<I', crc) + h[20:]
        return h + b'\0' * (SECTOR - len(h))

    # protective MBR
    mbr = bytearray(SECTOR)
    mbr[446:462] = struct.pack('<BBBBBBBBII', 0, 0, 2, 0, 0xee, 0xff, 0xff,
                               0xff, 1, min(USER_SECTORS - 1, 0xffffffff))
    mbr[510:512] = b'\x55\xaa'
    put(f, 0, bytes(mbr))
    put(f, 1 * SECTOR, header(1, last, 2))
    put(f, 2 * SECTOR, ents)
    put(f, (last - 32) * SECTOR, ents)
    put(f, last * SECTOR, header(last, 1, last - 32))


def put(f, user_off, data):
    if data:
        f.seek(USER_OFF + user_off)
        f.write(data)


def put_part(f, name, data):
    _, first, n, _, _ = part(name)
    if len(data) > n * SECTOR:
        sys.exit(f'{name}: {len(data)} bytes do not fit in {n * SECTOR}')
    put(f, first * SECTOR, data)
    print(f'  {name:12} {len(data):>11} bytes')


def sdat2img(f, z, list_name, dat_name):
    """Write system.new.dat into the system partition (transfer list v1-4)."""
    _, first, n, _, _ = part('system')
    base = USER_OFF + first * SECTOR
    lines = z.read(list_name).decode().splitlines()
    version = int(lines[0])
    cmds = lines[4:] if version >= 2 else lines[2:]
    dat = z.open(dat_name)
    total = 0
    for c in cmds:
        op, _, rng = c.partition(' ')
        if op != 'new':
            continue
        v = [int(x) for x in rng.split(',')]
        for a, b in zip(v[1::2], v[2::2]):
            f.seek(base + a * 4096)
            left = (b - a) * 4096
            while left:
                chunk = dat.read(min(left, 16 << 20))
                if not chunk:
                    sys.exit('system.new.dat is short')
                f.write(chunk)
                left -= len(chunk)
                total += len(chunk)
    print(f'  {"system":12} {total:>11} bytes (from system.new.dat)')


def mkext4(img, name, reserve):
    _, first, n, _, _ = part(name)
    size_kb = (n * SECTOR - reserve) // 1024
    off = USER_OFF + first * SECTOR
    # features the 3.10 kernel mounts
    subprocess.check_call(
        ['mke2fs', '-q', '-F', '-t', 'ext4', '-b', '4096', '-L', name,
         '-O', '^metadata_csum,^64bit,^huge_file,^flex_bg,^dir_nlink,'
               '^extra_isize,^orphan_file,^metadata_csum_seed',
         '-E', f'offset={off},lazy_itable_init=1,lazy_journal_init=1',
         img, f'{size_kb}k'])
    print(f'  {name:12} ext4, {size_kb} KiB')


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument('--ota', required=True)
    ap.add_argument('-o', '--output', required=True)
    ap.add_argument('--part', action='append', default=[],
                    metavar='NAME=FILE')
    ap.add_argument('--efs', metavar='DIR')
    a = ap.parse_args()

    total = USER_OFF + USER_SECTORS * SECTOR
    with open(a.output, 'wb') as f:
        f.truncate(total)
        write_gpt(f)
        with zipfile.ZipFile(a.ota) as z:
            for name, member in OTA_FILES.items():
                put_part(f, name, z.read(member))
            sdat2img(f, z, 'system.transfer.list', 'system.new.dat')
        if a.efs:
            for name in ('modemst1', 'modemst2', 'fsg', 'fsc'):
                p = os.path.join(a.efs, name + '.img')
                if os.path.exists(p):
                    put_part(f, name, open(p, 'rb').read())
        for spec in a.part:
            name, _, path = spec.partition('=')
            put_part(f, name, open(path, 'rb').read())
    for name, reserve in EXT4.items():
        mkext4(a.output, name, reserve)
    print(f'{a.output}: {total} bytes')


main()
