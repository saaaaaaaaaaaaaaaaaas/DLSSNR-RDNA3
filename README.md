# DLSSNR-AMD on RDNA3 — Linux / Proton

This repository maintains the **AMD RDNA3 Linux/Proton implementation**.

Native Windows-driver sources and the standalone Windows distribution inherited
from the upstream fork have been removed. This project is maintained for
Linux/Proton; it does not provide a native Windows build.

**Important:** the Linux/Proton build still cross-compiles Windows PE binaries
(`.dll`, `.asi`, `.addon64`) because Proton runs Windows game binaries.
Those files are part of the Linux/Proton runtime and must remain.

## Start here

- [RDNA3 project guide](README-RDNA3.md) — supported hardware, model setup,
  build, installation, checks and game results.
- [Z1 Extreme release instructions](docs/RDNA3-Z1E-RELEASE.md)
- [RDNA3 0.0.9 port report](docs/RDNA3-PORT-0.0.9.md)
- [Architecture](docs/ARCHITECTURE.md)
- [Third-party components and licences](THIRD_PARTY.md)

## Build

See [README-RDNA3.md](README-RDNA3.md) for prerequisites and the complete
build and installation procedure. The current Z1 Extreme Turbo release entry
point is:

```sh
bash fetch_deps.sh
bash linux/build/build_z1e_release.sh
```

The model is not included. The installer extracts it from a copy of
`nvngx_dlssnr.dll` supplied by the user. Do not use this project in online
games with anti-cheat.
