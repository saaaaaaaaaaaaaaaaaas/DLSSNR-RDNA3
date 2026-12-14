# DLSSNR-AMD — RDNA3 (Linux / Proton)

Community-maintained Linux/Proton port for AMD RDNA3 (Radeon RX 7000 / gfx11).

## Project lineage

- **Original upstream:** [mochizuki0323/DLSSNR-AMD](https://gitlab.com/mochizuki0323/DLSSNR-AMD)
- **RDNA3 base port:** [mauri870/DLSSNR-RDNA3](https://github.com/mauri870/DLSSNR-RDNA3)

## Credits and permissions

- **DittoSR:** [Vancete/DittoSR](https://github.com/Vancete/DittoSR) — use permitted by its author.

## What this port adds

- **Seamless Temporal NR:** causal motion-vector reprojection, depth/chroma-validated
  history, disocclusion handling and adaptive lighting/detail stabilization.
  Previous histories: 2 by default, or 1 for the original path. Optional
  **Optical Flow Lite** is off by default; resolution options are 25%, 50%
  (default) and 100% of the NR input.
- **Silver Ultra Performance shaders:** on Z1 Extreme, **New Wide** is 11.7%
  faster than Stock (PSNR delta −0.60 dB); **Budget** is 13.4% faster (−2.23 dB).
  These are NR-path measurements, not game-FPS gains.
- **Small Optimized / Ultra INT4:** import custom Small weights into an optimized
  hybrid with Performance/sink entries; optionally generate regular and sink
  Ultra INT4 packs. Weights are user-supplied and are not distributed.
- **Ditto Relight:** optional screen-space AO/GI plus depth/color-guided temporal
  reconstruction of the signed neural edit at reduced model resolution.
  Preserves current-frame texture and alpha; includes a **Before NR** lighting
  toggle. Lighting is off by default and works with Peripheral compression.

See the [RDNA3 implementation guide](README-RDNA3.md),
[Seamless Temporal NR report](docs/RDNA3-SEAMLESS.md),
[Ditto Relight report](docs/DITTO-RELIGHT.md),
[Small-model importer guide](docs/MODEL-BIN-IMPORT.md), and
[Silver Ultra measurements](docs/SILVER-WIDE-BOUNDED.md).

## Scope

- **Target:** Linux / Proton on AMD RDNA3. Native Windows-driver sources and
  the standalone Windows distribution have been removed.
- Windows PE files (`.dll`, `.asi`, `.addon64`) required by Proton remain
  part of the Linux/Proton runtime.
- The installer extracts NVIDIA model weights from a user-supplied
  `nvngx_dlssnr.dll`; weights are not included.
- Do not use in online games with anti-cheat.

## Build

For the Z1 Extreme Turbo package:

```sh
bash fetch_deps.sh
bash linux/build/build_z1e_release.sh
```

See [Z1 Extreme release instructions](docs/RDNA3-Z1E-RELEASE.md).

Temporal reconstruction now includes twelve independent experimental controls and six comparison profiles. Open NR Control with End, then Network > Seamless temporal NR. New experiments default off. See [temporal quality controls](docs/TEMPORAL-QUALITY.md) and [shadow controls](docs/TEMPORAL-SHADOWS.md) for behavior, measured costs and validation limits.
