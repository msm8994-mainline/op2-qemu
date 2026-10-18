# The Adreno 430 GPU

The stock OxygenOS userspace (the Adreno blob: EGL, GLES 1-3.1) runs on an
emulated Adreno 430: the boot animation, surfaceflinger's composition, the
apps and 3D all render on it, and the MDP scans the result out to the panel.
Everything runs in software on the host, so it is slow: the UI is sluggish
enough for "isn't responding" dialogs, and the 3D test app below runs at
2-5 fps.

The QEMU side (`src/qemu/hw/arm/oneplus2`, developed on the `gpu` branch):

- `msm_adreno4xx.c`: registers (RBBM, CP, VBIF), the command processor in
  its own thread (type 0/3 packets, indirect buffers, CP_SET_DRAW_STATE,
  CP_LOAD_STATE4, events and timestamps), GPU memory through the SMMU.
- `msm_adreno4xx_draw.c`: the 3D pipe: vertex fetch, VS, clipping,
  rasterization in 4x4 blocks on host threads, FS, depth/stencil, blending,
  GMEM (OCMEM) bins and the resolve pass (copies, clears).
- `msm_adreno4xx_ir3.c`: an ir3 interpreter (16 lanes in lock step).
- `msm_adreno4xx_tex.c`: formats and sampling, including the blob's tiled
  texture layout (measured with `textile`, below).
- `msm_smmu.c`: the GPU's SMMU (KGSL's per-process page tables).

## Running

Boot as usual (`tools/run-emmc.sh`); adb is the easy way in:

```bash
ADB_PORT=6555 tools/run-emmc.sh 3600
```

The first boot on a fresh overlay optimizes the apps ("Android is
upgrading") and takes about 8 minutes; later boots reach the home screen
(`sys.boot_completed`) in about 4.  Keep the screen on for testing:

```bash
adb -s 127.0.0.1:6555 shell settings put global stay_on_while_plugged_in 7
```

Android trims /data at boot (fstrim, and `discard` on the mount).  The eMMC
model now erases by unmapping, but on an older build that wrote the whole
partition into the qcow2 overlay (tens of GiB): keep an eye on its size.

## Tests (`tools/gputest`)

- `gltest.c`: GLES 2 in a pbuffer, checked with glReadPixels: clear, a
  colour-interpolated triangle, a blended texture, depth test, and a wide
  texture whose tiled layout is bank-swizzled.  `-d` saves
  each scene as `/data/local/tmp/gltestN.ppm`.  Build with the NDK
  (`aarch64-linux-android23-clang -O2 -o gltest gltest.c -lEGL -lGLESv2`),
  push to `/data/local/tmp` and run; it should print `PASS`.
- `textile.c`: uploads a texture whose texels hold their own coordinates and
  waits, so the GPU's copy can be dumped (see Debugging); this is how the
  tiled layout was measured (RGBA, LA, L, half and float, ETC1).
- `cube/`: a spinning lit cube in a GLSurfaceView, built without Gradle:

  ```bash
  sh tools/gputest/cube/build.sh
  adb -s 127.0.0.1:6555 install -r wt/gpu-work/cube/cube.apk
  adb -s 127.0.0.1:6555 shell am start -n net.op2qemu.cube/.CubeActivity
  ```

  It logs its frame rate under the tag `cube`.
- `kgsltest.c`, `build.sh`: KGSL alone, as the init of a test initramfs.

## Debugging

QMP (`tools/qmon.py qmp.sock '...'`):

- `qom-set /machine/gpu trace FILE` (`""` stops): every CP packet, shader
  disassembly, texture descriptors, each draw (pixels written, VS outputs,
  first vertex) and resolve (mode, destination and its physical address,
  the TTBR0 it ran under).  Traces grow by tens of MB per second of UI.
- `qom-get /machine/gpu status`: the CP's state, draw and pixel counts.
- `qom-set /machine/gpu dump "VA LEN FILE [TTBR0]"` (hex): GPU memory as
  the GPU sees it, or through another process's page table (TTBR0 from the
  trace).  HMP's argument parsing splits on spaces, so set it through QMP
  `qom-set` directly.
- `qom-get /machine/mdss status`: panel state and the layers of the last
  frame; `qom-set /machine/mdss dump "PIPE FILE"` saves a pipe's source.

For a hung guest, `gdbserver` in the monitor and `thread apply all bt`
against `wt/run-display/vmlinux.elf` (symbols recovered from the stock
kernel with vmlinux-to-elf) shows where each core is.

## What the blob does that the register docs don't say

From traces of the blob (Mesa's a4xx.xml is the reference for the rest):

- `RB_GMEM_BASE_ADDR` is an offset in OCMEM (0), not a physical address.
- Blits are RECTLISTs of two corners in window coordinates
  (`GRAS_CL_CLIP_CNTL` bit 20 turns the viewport transform off, 21 the
  perspective divide).
- `RB_COPY_CONTROL.MODE` in the resolve pass is a bit set: 1 copies the bin
  to memory, 2 clears (`RB_CLEAR_COLOR_DW0-3` packed in the destination
  format, components from FASTCLEAR) memory and the bin, 3 copies then
  clears the bin for the next one.  Bit 3 clears the bin's depth to
  `RB_DEPTH_CLEAR`.
- Tiled textures and render targets (`TEX_CONST_0.TILED`, MRT tile mode 3):
  2 KiB macrotiles of 128 bytes by 16 rows, row-major over the pitch, made
  of 4x4-texel blocks in an order per texel size; rows of 16 or more
  macrotiles swap macrotiles between rows (`x ^ 8 * (y & 1)`, and
  `^ 16 * (y >> 1 & 1)` for multiples of 32) (`a4_tiled_offset()`).
  Compressed textures stay linear.
- Fragment shader varying locations start at VPC location 8.
- The cat5 shadow flag is bit 50; every sampler carries LEQUAL.

## Not done


- Speed: no caching of shaded vertices, no JIT; the interpreter dominates.
- Binning: visibility streams are not produced; draws run in every bin.
- Not verified against the phone: mipmapped tiled textures, MSAA, GLES 3
  features beyond what the UI uses (transform feedback, instancing paths),
  compute.
