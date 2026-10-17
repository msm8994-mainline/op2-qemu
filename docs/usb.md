# USB and adb

The phone's USB port works through its real stack: the stock kernel's
`dwc3-msm`/`dwc3` drivers run the emulated Synopsys DWC3 controller, the
Android gadget (`android_usb`, FunctionFS for adb) enumerates to a USB host
built into the controller model, and that host pipes the adb interface to a
TCP socket. `adb connect` then talks to the phone's own `adbd`; nothing in
the guest is patched.

## Quick start

```sh
qemu-img create -f qcow2 -b $PWD/images/emmc.img -F raw run/emmc.qcow2
tools/op2_adb_authorize.sh run/emmc.qcow2          # once per overlay
EMMC=$PWD/run/emmc.qcow2 RUNDIR=$PWD/run ADB_PORT=6555 tools/run-emmc.sh 3600 &
adb connect 127.0.0.1:6555                       # once adbd is up (~1 min)
adb -s 127.0.0.1:6555 shell getprop ro.build.fingerprint
```

`ADB_PORT` adds
`-chardev socket,id=adb,host=127.0.0.1,port=N,server=on,wait=off,nodelay=on -global msm-dwc3.adb=adb`.
Use a port outside 5555-5585: the adb server probes those for emulators
and would take the socket's only connection. `nodelay=on` matters: without
it Nagle's algorithm and the adb server's delayed ACKs stall every adb
message by 40 ms.

The adb server retries a TCP device that is not there yet. If you connect
before `adbd` runs, `adb devices` shows the device as `offline` or
`authorizing` until it is up.

## USB debugging and authorization (user build)

OxygenOS 3.6.1 is a user build: `ro.secure=1`, `ro.debuggable=0`,
`ro.adb.secure=1`, and `default.prop` sets `persist.sys.usb.config=none`.
On a fresh `/data` the gadget stays off, so there is no adb. On the phone
you would turn on Settings > Developer options > USB debugging and tap
"Always allow from this computer" when it asks. Doing that leaves two files
in `/data`:

| file | content | owner, mode | SELinux label |
|---|---|---|---|
| `/data/property/persist.sys.usb.config` | `mtp,adb` (no newline) | root:root 0600 | `property_data_file` |
| `/data/misc/adb/adb_keys` | the host's `adbkey.pub`, one key per line | system:shell 0640 | `adb_keys_file` |

`tools/op2_adb_authorize.sh OVERLAY.qcow2 [KEY.pub]` writes them into the
userdata partition of a qcow2 overlay. The default key is
`~/.android/adbkey.pub`. The tool uses `qemu-storage-daemon` (a FUSE export
of the partition), `e2fsck -p` (to replay the journal of a run that was
killed) and `debugfs -w`. QEMU must not be running on the overlay. Running
the tool again is harmless; it adds a key only if that key is missing.
After boot, init loads the persistent property, sets
`sys.usb.config=mtp,adb` (`init.qcom.usb.rc`: OnePlus' VID 2a70, PID 9011,
functions mtp, mass_storage (the driver CD-ROM) and adb), and starts
`adbd`.

Authorization stays real. adbd still sends an AUTH token and checks the
signature against `adb_keys`. A connection from an unknown key gets the
token again, and on a phone it would wait for the dialog. Tested: a raw
CNXN gets `AUTH 1` (a 20-byte token), and a bad signature gets `AUTH 1`
again.

## What is modelled

`hw/arm/oneplus2/msm_dwc3.c` (`msm-dwc3`, 0xf9200000, SPI 131 core, 133
HS PHY, 180 power events):

- **DWC3 2.50a core.** GSNPSID and GHWPARAMS0-8 come from the real phone
  (`/sys/kernel/debug/f9200000.dwc3/regdump` in TWRP): 16 IN and 16 OUT
  endpoints, two event buffers, and a DRD core with SRP support, so
  `dwc3_otg` runs. The model covers GCTL/DCTL soft resets,
  RUN_STOP/DEVCTRLHLT, DSTS (high speed, SOF number), GEVNTADR/SIZ/COUNT,
  DEVTEN gating, DGCMD and DALEPENA.
- **Endpoint commands.** DEPCFG, XFERCFG, STARTCFG, START/UPDATE/END
  transfer (transfer resource index in DEPCMD), and SET/CLEAR stall.
  Commands complete at once.
- **TRBs.** TRBs are processed in guest memory, with HWO, LST, CHN, CSP,
  IOC and link TRBs. Remaining sizes are written back, and short packets
  end OUT transfers.
- **Events.** USB reset and connect done (high speed) when the host resets
  the bus. XferNotReady, XferInProgress and XferComplete per endpoint (the
  control stages too). EPCMDCMPLT and CMD_CMPL on IOC.
- **QSCRATCH.** The HS PHY controls written by `phy-msm-hsusb` are read
  back. Charger detection reports an SDP: DCD done, no line state, no
  voltage on D-. PWR_EVNT_IRQ_STAT/MASK, and L2 entry when the USB2 PHY
  is suspended. The DBM is plain storage; BAM/IPA functions aren't used.
- **The built-in USB 2.0 host.** It starts when RUN_STOP is set and VBUS is
  present: a 100 ms debounce, a bus reset, then device descriptor, address,
  configuration, string 0 and serial, and SET_CONFIGURATION. It finds the
  interface with class ff, subclass 42, protocol 01 and moves its bulk IN
  and bulk OUT endpoints. Each adb message from TCP goes out as two
  transfers, the 24-byte header and then the payload, in 512-byte packets
  ending with a short one. That is how a real host sends them, and
  FunctionFS reads (rounded up to 512 bytes) rely on it. When RUN_STOP
  drops (adbd or the gadget restarts), the TCP client is dropped too, the
  way unplugging drops a USB device. If the TCP client leaves in the middle
  of a message, the host resets the bus and enumerates again.

`hw/arm/oneplus2/msm_usb_phy.c` (`msm-usb-phy`):

- **QMP USB3 PHY** (0xf9b38000). Revision 0x10000001, a guess between the
  driver's two tables. PCS_STATUS.PHYSTATUS clears once the PHY is out of
  SW_RESET, powered and started.
- **AHB2PHY** (0xf9b3e000) and **USB2 PHY CSRs** (0xf9b3a000): storage.

## VBUS and the PMIC

VBUS comes from PMI8994's smbcharger. `qpnp-smbcharger` defers until
`dwc3-msm` registers the `usb` power supply. It then reads usb_chgpth
(SID 2, 0x1300) RT_STS (USBIN_SRC_DET) and INPUT_STS (USBIN_LV) and reports
`usb present` to `dwc3-msm`. The register images in `images/pmic` were
dumped with the phone on a cable, so the emulated phone boots with a cable
in, and no PMIC change was needed. The boot log matches the real phone's:

```
SMBCHG successfully probe ... batt=1 dc=0 usb=1
msm-dwc3 f9200000.ssusb: DWC3 exited from low power mode
msm-dwc3 f9200000.ssusb: chg_type = USB_SDP_CHARGER
dwc3 f9200000.dwc3: Avail curr from USB = 500
```

There is no cable unplug yet. That would mean clearing the usb_chgpth
RT_STS bits with their USBIN_UV/SRC_DET interrupts (`qpnp_set_rt` in
`msm_spmi.c`) together with `msm-dwc3.vbus`.

`msm-qusb-phy f9b39000.qusb: invalid resource` is expected: it is the
secondary port's PHY, and the real phone logs the same line.

## Performance

| transfer | rate |
|---|---|
| push (host to device) | about 0.9 MB/s |
| pull (device to host) | 0.8-1.5 MB/s |

`adb shell true` takes about 6 ms per round trip. The limit is the guest:
TCG vCPUs that are also busy with the first boot. The model's main-loop
thread stays near 5 % CPU.

## Debugging

`-d guest_errors` (the default) logs the host's progress to `qemu.log`:

```
msm-dwc3: device 2a70:9011
msm-dwc3: configuration 1, adb in ep9 out ep6
msm-dwc3: serial "0p2e0001"
msm-dwc3: device configured, adb found
```

These lines go through the trace log mask, which is always on. Babble and
event-buffer overflows go to `guest_errors`. On the guest side, when the
debug boot image's shell is available,
`/sys/class/android_usb/android0/state` should read `CONFIGURED`.
