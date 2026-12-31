# DLSSNR-AMD — RDNA3 (Linux / Proton)

Community-maintained Linux/Proton port for AMD RDNA3 (Radeon RX 7000 / Z1 Extreme / gfx11).

## Project lineage

- **Original upstream:** [mochizuki0323/DLSSNR-AMD](https://gitlab.com/mochizuki0323/DLSSNR-AMD)
- **RDNA3 base port:** [mauri870/DLSSNR-RDNA3](https://github.com/mauri870/DLSSNR-RDNA3)

## Credits and permissions

- **DittoSR:** [Vancete/DittoSR](https://github.com/Vancete/DittoSR) — use permitted by its author.

## What this port adds

### Temporal Reconstruction (fixed-cadence N2–N4)

- **Causal motion-vector reprojection:** runs full neural inference on a fixed
  real-frame interval (`N=2` by default, configurable `N=2..4` in **NR Control →
  Network → Temporal Reconstruction**, or `[Temporal] Enabled=0` for full NR on
  every frame). Camera movement, cuts and frame-generation callbacks do not
  trigger off-cadence inference.
- **Full RenoDX & wilsjo2 route support:** works across OptiScaler (Before
  upscale, After upscale, Present), D3D12, Vulkan/DXVK and the ReShade add-on.
  Supports Interleaved multi-slot passes with slot-age composed motion vectors,
  staggered cadence, DRS buffer reuse and generated-frame protection on D3D12
  Present.
- **NetworkHistory across skips:** restores Pre and Post learned history across
  skipped frames (with **Fast** and **Fused** paths enabled by default).
  Validates correspondences with luminance-invariant chroma, dark-noise
  tolerance, wide luma cut rejection, bidirectional affine depth-slope tracking
  and smooth low-confidence roll-off. On non-8-bit targets at `Intensity = 1.0`
  without Style grading, stabilized full-frame output is written back into the
  network history anchor to keep Pre/Post history aligned with SeamlessHistory.
- **Frame generation (XeMFG) stability & Release:**
  - **Release** slider (0–500 ms, default 100 ms) controls exponential color and
    lighting transition time on trusted surfaces (0 keeps adaptive smoothing).
  - **Auto (OptiScaler XeSS MFG)** mode scales stability strength automatically
    by requested generated frames (or use **Manual** for any FG provider /
    testing). **Apply XeFG motion settings** restores the tested preset while
    preserving interval and depth capture.
  - Seven motion/lighting guards default on (`DetailContinuity`,
    `AdaptiveNRTransition`, `DisocclusionProtection`, `TemporalPrediction`,
    `MotionCompensatedRelease`, `TemporalDerivativeLimiter` for both luma and
    chroma, and `AdaptiveDarkeningLimit`), with optional INI controls for
    `BackgroundLightingCache`, `DarkRegionConfidence`,
    `BidirectionalMotionValidation` and `OpticalFlowLite` (25% / 50% / 100%).
- **Reprojection quality & fallback motion:** choose between **Standard**,
  **Adaptive fill** (local lighting borrowing with `HoleFill`) and **Adaptive
  fill + cubic detail** in NR Control. Includes a full-resolution fallback
  motion estimator when game motion vectors are unavailable.

### RDNA3 performance & memory optimizations

- **Lower VRAM footprint:** strips unused FP8 weight matrices from INT4 routes,
  reduces two-history Temporal storage from 208 to 152 bytes per NR pixel,
  shares scratch across serialized passes, retires inactive histories after GPU
  completion and budgets optional Temporal/Interleaved/DRS allocations in Memory
  Guard.
- **Silver Ultra Performance shaders:** on Z1 Extreme, **New Wide** is 11.7%
  faster than Stock (PSNR delta −0.60 dB); **Budget** is 13.4% faster (−2.23
  dB). These are NR-path measurements, not game-FPS gains.
- **Turbo compute improvements:** streams Swin MLPs across Turbo profiles,
  simplifies bounded ViT probability rounding, skips empty padded ViT WMMA
  tiles while preserving softmax normalization and fuses Interleaved motion
  recording with composition.
- **Small Optimized / Ultra INT4:** import custom Small weights into an
  optimized hybrid with Performance/sink entries; optionally generate regular
  and sink Ultra INT4 packs. Weights are user-supplied and are not distributed.

### Ditto Relight & NR Control

- **Ditto Relight:** optional screen-space AO/GI plus depth/color-guided
  temporal reconstruction of the signed neural edit at reduced model resolution,
  with specialized half/quarter-scale LDS kernels and native sampling.
  Preserves current-frame texture and alpha; includes a **Before NR** toggle.
  Lighting defaults off and works with Peripheral compression.
- **NR Control & amortized timing:** press **End** to open NR Control. The
  Status table, OSD and bottom footer report amortized **Net (`Net / N`)**,
  **Proc (`Total − Net / N`)** and **Total** averaged over a 12-frame rolling
  window (`lcm(1, 2, 3, 4)`) so timings stay steady across N1–N4 without
  cadence ripple.

## Documentation

- [RDNA3 implementation guide](README-RDNA3.md)
- [Seamless Temporal NR report](docs/RDNA3-SEAMLESS.md)
- [Frame-generation stability](docs/FG-STABILITY.md)
- [NetworkHistory across skips](docs/Z1E-011-7-RELEASE.md) & [Z1E Turbo profiles](docs/Z1E-011-8-RELEASE.md)
- [Interleaved cadence](docs/INTERLEAVED-CADENCE.md)
- [Ditto Relight report](docs/DITTO-RELIGHT.md)
- [Small-model importer guide](docs/MODEL-BIN-IMPORT.md)
- [Silver Ultra measurements](docs/SILVER-WIDE-BOUNDED.md)
- [Z1 Extreme release instructions](docs/RDNA3-Z1E-RELEASE.md)

## Scope

- **Target:** Linux / Proton on AMD RDNA3. Native Windows-driver sources and
  the standalone Windows distribution have been removed.
- Windows PE files (`.dll`, `.asi`, `.addon64`) required by Proton remain part
  of the Linux/Proton runtime.
- The installer extracts NVIDIA model weights from a user-supplied
  `nvngx_dlssnr.dll`; weights are not included.
- Do not use in online games with anti-cheat.

## Install

Extract the release archive and run:

```sh
bash install.sh "<folder with the game's exe>" --dll "<your nvngx_dlssnr.dll or zip>"
```

Press **End** in-game to open NR Control.

## Build

For the Z1 Extreme Turbo package:

```sh
bash fetch_deps.sh
bash linux/build/build_z1e_release.sh
```
