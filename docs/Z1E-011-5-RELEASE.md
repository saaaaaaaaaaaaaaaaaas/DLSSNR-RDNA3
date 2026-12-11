# Z1 Extreme v0.1.1-z1e.5

Requested source destination: `origin/main`. Release tag: `v0.1.1-z1e.5`.
Asset: `DLSS-NR-AMD-Vulcan-Linux-0.1.1-alpha-hotfix-z1e.5-RDNA-3.tar.gz`.
Linux/Proton x86_64, RDNA3, Turbo only. The new publication request supersedes
the earlier local-only delivery preference.

Changes: Wide now uses the qualified exact streamed MLP; the installer adds
Budget. Two-history temporal reconstruction, optional Optical Flow Lite and
25/50/100% flow resolution are included in all runtime consumers. Defaults are
two histories, flow off, 50% flow resolution; Ditto Lighting stays off.
Ditto Relight, peripheral compression, Fast Interleaved, custom Small INT4
imports and model-switch recovery are retained.

| Release check | Required result |
| --- | --- |
| Provenance | Current main and prior public tag are ancestors; normal fast-forward publication |
| Scope | RDNA3/Turbo/x86_64 only, no proprietary models or NVIDIA DLLs |
| Wide/Budget | Package SPIR-V hashes match the GPU-qualified variants |
| Temporal reconstruction | Three matching modules in every network adapter folder; all three PE consumers contain the new ABI guard |
| Defaults | Every installer INI agrees on histories, flow, sharpness and Lighting |
| Package | SPIR-V validation, PE imports, model-free audit, disposable install/reinstall/remove checks |
| Publication | Exact requested archive name, SHA-256, source revision, tag and public asset verified |

The default generic stored-golden mismatch predates this release; current raw
outputs and layer hashes remain identical. The new variants have independent
Wide/NVIDIA quality checks. No golden is changed. Live-game/HDR qualification
remains separate from the native GPU fixtures.

Build the audited package from committed inputs:

```sh
NR_GPU=rdna3 NR_ARCH=x86_64 NR_SHADER_PROFILE=z1-extreme-turbo \
NR_VERSION=0.1.1-z1e.5 NR_JOBS=2 NR_SHADER_JOBS=2 \
NR_RELEASE_ASSET_NAME=DLSS-NR-AMD-Vulcan-Linux-0.1.1-alpha-hotfix-z1e.5-RDNA-3.tar.gz \
bash linux/build/build_z1e_release.sh artifacts/z1e5
```

The asset filename carries the upstream alpha/hotfix label; runtime version and
release tag are `0.1.1-z1e.5`. Pinned dependencies are used throughout. No model
environment variables reach the release package builder.
