# Silver Ultra Wide: Maximum

Maximum reduces a complete Silver Ultra Wide neural pass by **19.7% at 720p**
and **20.6% at 1080p** on the local Z1 Extreme. This is the fastest tested
candidate. The owner explicitly prioritized speed over additional image error.
These are neural-pass timings, not measured game FPS gains.

| Native processing extent | Current Wide | Maximum | Time reduction |
| --- | ---: | ---: | ---: |
|1280×720|56.538ms|45.382ms|19.73%|
|1920×1080|121.855ms|96.742ms|20.61%|

Source base:`6511a1a`; branch:`perf/silver-ultra-wide`. Target: AMD Ryzen Z1
Extreme / RADV PHOENIX / Mesa 26.2.6-arch3.1. Each primary extent used three
alternating processes per case, eight warmup passes and 20 measured passes per
process. GPU clocks and cycles are recorded in the companion JSON. Optional
per-case Vulkan caches reduce compilation time outside the measurement window;
the cached Wide output matches the uncached control byte for byte.

## What changes

C64/C128/C256 Swin MLPs keep the first one of eight hidden 16-channel fragments
per head. Attention, residual paths, input/output and the ViT remain. Packed
FP16 expansion uses a minimum pair where required, but the middle reduction
consumes only the selected fragment. Physical weight strides and allocations
stay unchanged; no uninitialized omitted fragment is consumed. Existing Wide
FP16 boundaries are retained. No new model, weight fitting or weight pack is
required. This deliberately changes the network and its image.

The image change is substantial: RGB PSNR to current Wide is 26.97 dB on Tomb
Raider at 1080p and 24.18 dB on Witcher3. These compare to Wide, not independent
ground truth. Lighting, color and fine detail can differ. Native full-frame
pairs, fixed motion frames and difference images are under
`build/silver-wide/review/`. The control Wide option remains available.

## Verification

- Maximum: all79 Vulkan1.3 SPIR-V modules validate. Canonical main shader bytes
  match the measured research candidate; temporal variants were rebuilt.
- Six primary GPU processes per extent; output finite and deterministic.
  Four additional processes on the second natural scene confirm determinism.
- 96 moving frames across Wide/Maximum, full NR and N2: correct 24/12 full passes,
  unchanged alpha, zero NR on simulated FG x4 frames. Cut, depth and invalid
  motion are included. This is a short procedural stress check.
- Default generic SPIR-V and markers are byte-identical before/after. All seven
  saved raw control images match before/after, including the in-place engine path.
  Quantization/decoder tests pass; both exhaustive 2^32-input rounding checks
  report zero errors, and the WMMA lane test passes.
- The stored default golden mismatch existed before this change:1080p is 59.0 dB
  from the stored golden,1440p/4K are CLOSE. The complete check therefore returns
  FAIL before and after, with identical layers and actual images. No golden is
  replaced and no passing golden verdict is claimed.
- Installer fixture covers Maximum copying, removal, original data, unrelated
  plugins, reinstall and interrupted uninstall. Unsupported build combinations
  reject before deleting existing output.

The initial screen also tested half/quarter hidden widths and lower-precision
arithmetic. Half/quarter/eighth measured47.557/45.736/45.065ms in one preliminary
720p process each, versus55.755ms Wide. Lower-precision math and normalization
were rejected at 157.783/156.670 ms. The screen was stopped after those six rows;
no measurement from the unfinished group2 process is used. Only the selected
candidate received the repeated final timing and motion qualification.

## Build and delivery

```sh
python3 linux/build/build_network.py rdna3 --ultra \
  --profile z1-extreme-turbo --ultra-f16-widths 64 128 256 \
  --ultra-mlp-divisor 8 --out build/silver-maximum
```

Maximum is restricted to RDNA3 Silver Ultra. Divisors 2/4/8 remain explicit
approximation choices; omission preserves the original network. Approximation
builds have separate default output directories, so they do not overwrite stock
Ultra builds. `speed-candidate.json` records the exact network and flags.

Z1 Turbo package builds include `silver-ultra-variants/maximum`. The installer
accepts `--silver-ultra maximum`; its default choice is unchanged. The current
local delivery is a model-free shader overlay, with original Wide shaders for
rollback. No full DLL package, official release tag or live game benchmark is
claimed. No NVIDIA model, extracted tensor or DLL is distributed.

Native commands, logs, model/shader hashes, telemetry and raw captures remain
in `build/silver-wide/`. Numeric public evidence is in [SILVER-WIDE-SPEED.json](SILVER-WIDE-SPEED.json).
