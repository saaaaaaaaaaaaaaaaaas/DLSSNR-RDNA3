# DLSSNR-AMD — RDNA3 (Linux / Proton)

A community-maintained Linux/Proton port of DLSSNR-AMD for AMD RDNA3
(Radeon RX 7000 / gfx11).

## Project lineage

- **Original upstream:** [mochizuki0323/DLSSNR-AMD](https://gitlab.com/mochizuki0323/DLSSNR-AMD)
- **RDNA3 port this project is based on:** [mauri870/DLSSNR-RDNA3](https://github.com/mauri870/DLSSNR-RDNA3)

This repository continues development of the RDNA3 Linux/Proton port.

## Scope

- **Target:** Linux / Proton on AMD RDNA3.
- Native Windows-driver sources and the standalone Windows distribution have
  been removed; this repository does not provide a native Windows build.
- Windows PE files (`.dll`, `.asi`, `.addon64`) required by Proton remain
  part of the Linux/Proton runtime.
- NVIDIA model weights are not included. The installer extracts them from a
  copy of `nvngx_dlssnr.dll` supplied by the user.
- Do not use in online games with anti-cheat.

## Build

For the Z1 Extreme Turbo package:

```sh
bash fetch_deps.sh
bash linux/build/build_z1e_release.sh
```

See the [RDNA3 guide](README-RDNA3.md) for supported configurations, model
setup, installation, validation and game results, and the
[release instructions](docs/RDNA3-Z1E-RELEASE.md) for the Z1 Extreme build.
