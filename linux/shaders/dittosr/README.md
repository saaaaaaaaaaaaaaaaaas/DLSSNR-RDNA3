# Ditto Relight for RDNA3

This Vulkan integration adapts the motion, upscale and lighting shaders from
[DittoSR 0.7.1](https://github.com/Vancete/DittoSR/tree/fa2b9ed4480ee0d3d3d55633960d28aa313baa74)
to the 0.5.4 constants and resource layout. Other passes retain their 0.5.4 base.
The port omits optional moment textures, checkerboard GI and local exposure.
`prepare.comp` and `residual.comp` belong to this integration.

The API-neutral settings and constant builders in `linux/src/core/dittosr/`
retain the upstream layouts; the RDNA3 sharpness default is 1.0.
`dittosr-legacy/` preserves the previous
v0.4.0 shaders/settings for the unchanged RDNA4 path; it is not built for RDNA3.

The RDNA3 integration runs FP32 SR on an encoded signed log-ratio edit, not on
the whole neural image. Full-size color/depth guide its final reconstruction;
NR's original full-size composition retains source texture and alpha.
Relight operates on the full-size reference before NR encoding, with its main
lighting/filter/history passes at half size, then depth/normal-aware upsampling.
Lighting resolution is independent of model resolution. The curve is baked.

MIT: `LICENSE`; Qualcomm GSR2 BSD: `licenses/LICENSE-snapdragon-gsr.txt`;
CORTAO MIT: `licenses/LICENSE-cortao.txt`; FidelityFX CACAO MIT:
`licenses/LICENSE-fidelityfx-sdk.txt`. All four notices accompany the binaries.
See `docs/DITTO-RELIGHT.md` for controls, qualification and limitations.
