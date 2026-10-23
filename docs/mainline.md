# Android on a mainline kernel (`-M oneplus2`)

Goal: LineageOS on a mainline Linux kernel booting to the launcher on the
emulated OnePlus 2, with the same machine model the stock 3.10 OxygenOS runs
on.  Where a mainline driver uses the hardware differently from the
downstream one, the model is fixed to behave like the real hardware for
both; nothing is special-cased for mainline.

## Sources

- Kernel: [Android4Lumia950/linux](https://github.com/Android4Lumia950/linux)
  `master` (7.3-rc2), mainline with MSM8994/8992 work for the Lumia 950/XL
  ("octagon"): PMI8994 SMBCHG and fuel gauge, GPU supplies and clocks,
  ADSP remoteproc, sound.  Upstream already has the SoC: `msm8994.dtsi`
  (RPM over SMD, SMEM/SMP2P, SPMI, TLMM, GCC/MMCC, SDHCI, BLSP UART/I2C/SPI
  with BAM, DWC3, MDP5 + DSI with the 20nm PHY, Adreno 430 + its IOMMU,
  OCMEM, interconnects, ADSP), and boards to crib from (Lumia octagon, Nexus
  6P angler, Sony kitakami, LG bullhead/h815, Xiaomi libra).
- Android: LineageOS 23.2 with the mainline device trees:
  - [device/mainline/qcom-common](https://github.com/LineageOS/android_device_mainline_qcom-common)
    (per-SoC `soc/<soc>/` board/product/init; mesa, swiftshader, USB gadget
    and boot HAL options; rmtfs, pd-mapper, tqftpserv, hexagonrpcd),
    `device/mainline/common`, `hardware/mainline/qcom`,
    `kernel/mainline/configs` (defconfig fragments), `external/tinyhal`.
  - [device/xiaomi/mi89xx-mainline](https://github.com/LineageOS/android_device_xiaomi_mi89xx-mainline)
    as the model of a device on top of them: kernel source + DTB list +
    config fragments + modprobe lists + fstab + init + overlays.
  - The OnePlus 2 tree for 23.2 (3.10 kernel):
    [device_oneplus_oneplus2](https://github.com/davigamer987/device_oneplus_oneplus2/tree/lineage-23.2),
    [vendor_oneplus_oneplus2](https://github.com/davigamer987/vendor_oneplus_oneplus2/tree/lineage-22.2)
    for partitions, overlays, properties and firmware.

## Plan

1. Kernel (built on the build server, `~/op2-mainline/linux`, clang):
   - `arch/arm64/boot/dts/qcom/msm8994-oneplus-oneplus2.dts` from
     `msm8994.dtsi` plus the OnePlus 2's board: memory map, PM8994/PMI8994
     regulators, eMMC on SDCC1... as the stock DT has them
     (`op2-src/fw/boot/dtb11.dts`, `phone/live.dts`): UART2 on 0xf991e000
     (ttyMSM0), SDHCI 0xf9824900, BLSP1 QUP I2C 2 (S3320 touch, TPS65132)
     and 6 (S1302 keys, VL6180), gpio-keys (volume, hall), the alert slider,
     the JD35695 command-mode DSI panel, Adreno 430, DWC3.
   - Boot it in the emulator with `-kernel` (the machine's LK hand-off) to an
     initramfs shell on the serial console, then fix what the models do
     differently from the hardware.
2. Android (`~/op2-mainline/lineage`, LineageOS 23.2): add `soc/msm8994` to
   qcom-common and a `device/oneplus/oneplus2-mainline` modelled on
   mi89xx-mainline, with Mesa freedreno for the Adreno 430.  Build lean
   (no gapps); bring back boot/system/vendor images only.
3. Run: the emulator stays on the workstation (the server has no QEMU build
   dependencies and no root to install them); a new eMMC image built by
   `tools/op2_mkemmc.py` from the Lineage images, used through a qcow2
   overlay.

QEMU changes go on the `mainline` branch (worktree `wt/mainline`).

## Status

Kernel tree on the build server: `~/op2-mainline/linux`, branch
`oneplus2` (on Android4Lumia950 `master`, `eb871dc826`); built by
`~/op2-mainline/op2-build.sh` (arm64 defconfig with the non-Qualcomm
platforms off plus `op2.config`, AOSP clang r522817).

Works (`tools/run-mainline.sh boot.img`, the test initramfs in
`~/op2-mainline/initramfs`):

- all 8 CPUs (PSCI: the OnePlus 2's TZ, `tz.mbn`, has the PSCI function
  IDs as the upstream dtsi's `enable-method = "psci"` expects; the machine
  answers the calls the TZ model does not claim through QEMU's PSCI),
  serial console, RPM (SMD clocks, power domains, regulators), SPMI PMICs,
  eMMC (the real GPT's 43 partitions), touch (RMI4), volume/power keys,
  the hall sensor;
- display: msm DRM, MDP5 1.9 in command mode, DSI 6G with the 20nm PHY,
  the JD35695 panel (new driver, `drm/panel/panel-jdi-jd35695.c`), the
  framebuffer console on it;
- the Adreno 430 initialises (CP init through the IOMMU).

Model fixes this needed (branch `mainline`), each matching the hardware
for both kernels: the UART DM v1.4 deprecated register offsets; voted
PLLs in FSM vote mode with LOCK_DET; RPM ACKs in the firmware's format;
the MDP's IOMMU as the full SMMU v1 (64-bit TTBR, LPAE); DSI_VERSION at
0x1f4; SDCC5 UHS-I and 1.8 V eMMC signalling; UART breaks; DWC3 "No
Response Update Transfer" (mainline starts bulk endpoints on an empty TRB
and only updates them that way: without it adb stays offline).

Kernel fixes: the Lumia's dual-LM command mode patch made every MSM8994
DSI command mode interface dual-LM; it now needs a slave DSI encoder.

Notes:
- LK puts a 64-bit kernel at 0x80000 and the DTB at 0x2000000 without
  checking that they overlap: the decompressed Image must stay under
  31.5 MB (the machine warns), so most drivers are modules.
- Open: SDHCI's power IRQ wait times out once and asks for a 3.3 V I/O
  level on a 1.8 V rail; the S3320 model has no F12 register descriptors
  (mainline's RMI4 driver reads them; to be read off the phone).
- Android: LineageOS 23.2 synced in `~/op2-mainline/lineage` (local
  manifest `op2-mainline.xml`).

## Android (LineageOS 23.2)

- `device/mainline/qcom-common` (branch `oneplus2`): `soc/msm8994` as
  qcom-common's docs/ADDING_A_SOC.md asks (`msm8994` mapped in
  `optional/options.mk`, listed in `soc/README.md`): arm64 A53+A57, the
  boot device `soc@0/f9824900.mmc`, the stock LK's boot image (v0,
  `Image.gz-dtb`, base 0, 4 KiB pages), `linux_firmware_qcom-a420`,
  `msm_drm_quirks` (sets the OpenGL ES version from the GPU id).  Modem
  services stay off until the modem runs under mainline.
- `device/oneplus/oneplus2_mainline` (own git repo): modelled on
  `mi89xx-mainline`; the OnePlus 2's own GPT (vendor in system, 2.5 GiB),
  first stage mount of system as root, msm/panel/WLED as vendor modules,
  Mesa freedreno (`TARGET_GRAPHICS := mesa`; no Vulkan: Mesa has none
  below a6xx), `TARGET_INITIAL_BRINGUP` (permissive, console as root).
- Kernel: the Android patches the mainline device trees list (configfs
  gadget uevent for USB/adb, memfd-ashmem shim for the codecs).
- Build: `~/op2-mainline/lineage-build.sh`
  (`lineage_oneplus2_mainline-bp4a-userdebug`, `WITH_ADB_INSECURE=true`:
  Lineage's userdebug is otherwise `ro.debuggable=0`, which leaves adb out
  of `persist.sys.usb.config`); Mesa's host side needs python mako
  (`~/op2-mainline/pylib`) and `ALLOW_NINJA_ENV`.
  `~/op2-mainline/pack-images.sh` unsparses system; then
  `tools/op2_lineage_emmc.sh images/lineage` makes `images/emmc-lineage.img`
  for a qcow2 overlay.  After a kernel change, build `systemimage` again
  on its own (or delete `system.img` first): the system image does not
  depend on the kernel module install and can be packed with the old
  modules ("disagrees about version of symbol module_layout").

Fixes it took to boot:
- kernel 7.3's `validate_fs_switch()` reset init's shared `fs_struct` to
  nullfs when PID 1's root changed (first stage → system): init's property
  thread then saw no `/sys/fs/selinux`, every property set failed and init
  hung in `wait_for_coldboot_done`.  Patched to only warn.
- `vendor/lineage` `kernel.mk`: with vendor inside system the vendor
  module list needs the `vendor/` prefix.
- fstab: system mounts at `/system` (system-as-root), not `/`.
- No metadata partition in the GPT: aconfigd keeps flag storage in
  `/metadata/aconfig` only, so without it every runtime flag reads false,
  `android.permission.RANGING` is never defined and system_server dies in
  `AppOpService`.  `/metadata` is a tmpfs mounted `on fs`.
- The bring-up composer (`drmfb`, `TARGET_INITIAL_BRINGUP`) could not
  import a single buffer, so the panel kept showing fbcon:
  `device/mainline/common` only built its minigbm importer for
  `TARGET_GRAPHICS_ALLOCATOR_HAL=minigbm`, not `minigbm-upstream` (same
  handles); and the importer took every FD as a plane, but gralloc4
  handles end with a metadata FD.  Both fixed (branches `oneplus2` in
  `device/mainline/common` and `hardware/mainline/common`).
- userdata must be `latemount` (as mi89xx-mainline has it): mounted in the
  early `mount_all` pass, the late pass mounts nothing and init sets
  `ro.crypto.state=unsupported`; the framework then takes CE storage as
  always unlocked and never unlocks it, which only works on the first
  boot (vold unlocks a new user itself).  Every later boot failed to
  prepare app data, wiped the DE app directories and crash-looped on
  LineageSettingsProvider.
- `CONFIG_ANON_VMA_NAME` (bionic and ART name their mappings).

With those, LineageOS boots to the setup wizard and the launcher, drawn
by Mesa freedreno on the Adreno 430 model, and boots again from the same
data (`sys.boot_completed=1` after about 17 minutes on the first boot,
10 on later ones); adb works.  Open:
- Some frames during transitions come out wrong on the Adreno model
  (status bar mirrored or misplaced, black areas); the settled screens
  are right.  CP_SET_BIN (hardware binning) is not interpreted.
- system_server restarts a few times after boot: media.extractor aborts
  (UBSan, `channels * blocksizes[1]` in Tremolo's `res_unpack`, so the
  Vorbis identification header was not parsed) while system_server's
  sound loading waits on it, and system_server aborts in turn.
- Bluetooth: the default HAL has no controller, so the Bluetooth app
  crash-loops.

Graphics: the stock Adreno blob (V@258, 2017: OpenGL ES 3.2 + AEP,
Vulkan 1.0) needs the downstream KGSL kernel driver and Qualcomm's
gralloc/ION; under mainline the choice is Mesa freedreno or SwiftShader.

## Model accuracy to check against the stock kernel

Android4Lumia950's A430 bring-up found on real hardware: (1) TZ's IOMMU
secure configuration call (SCM 18) with GX off returns -EINVAL and the
SoC takes an SError, so the GPU must not runtime-suspend; (2) the first
GPU buffer at IOVA 16 MiB takes a permission fault.  The TZ and SMMU
models reproduce neither yet.
