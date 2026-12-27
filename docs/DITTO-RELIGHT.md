# Ditto Relight on RDNA3

## Contour update after Fog Fast

The previous distant-edge mask tapered the extra gain over the filter footprint.
Even two identical colors with the same neural correction could produce a stripe.
The corrected filter retains extra gain and bounds the edit on weak distant
silhouettes using two samples three low-resolution texels away along the dominant
depth change. Strong visible edges and the near path retain normal processing.
Thin low-contrast details can still be attenuated. The fog test also checks a
uniform strip across depth boundaries with lighting disabled.

A moving 512×288 chart used the analytic network and 90% resolution.
The OptiScaler dlssg-to-xefg DLL and libxess_fg.dll ran through D3D12 under Wine,
with three requested intermediate frames per real frame. After three warmup
frames, the uniform strip had no luma deviation above half an 8-bit code value.
On the one-pixel stripe, mean width above that threshold fell from 3.68 to
0.58 pixels per boundary in generated frames. A separate static material step
became steeper (red gain discontinuity 0.103 to 0.150).

The menu shows Ditto settings only while Ditto is selected. Camera calibration,
fine detail strength and SR sharpness remain available in the layer INI.

## Local Vulkan update based on DittoSR 0.7.1

The [0.7.1 source](https://github.com/Vancete/DittoSR/tree/fa2b9ed4480ee0d3d3d55633960d28aa313baa74)
provides motion, reconstruction and lighting changes. The port preserves the existing
constant layout, INI settings and signed log-ratio representation. It omits local
exposure, optional moment textures and checkerboard GI. Two RG8 motion images
are now allocated only for the previous shader, saving 4 bytes per low-resolution
pixel per NR pass with the new shaders, before alignment.

With Lighting off, the residual filter already has the source luma and depth.
At distant depth discontinuities with weak visible contrast it relaxes depth rejection,
prefers the smoother estimate of the edit and reduces extra detail gain.
The full-resolution source stays intact. Lighting also uses color to guide AO/GI
upsampling and fades indirect light over the AO fade range.
There is no engine fog mask. The device-depth heuristic depends on projection
and can soften genuine low-contrast distant detail even in clear weather.

Set `NR_TEST_DITTO_FOG=1` for the ditto_relight_motion test to run a 1130×470
synthetic scene with two materials at 160 and 650 units. Their blue values straddle
the test network's material threshold. The test measures absolute differences
in red output/input gain across each boundary and 30 pixels away.
On Z1 Extreme, Lighting off, the boundary value fell from 0.2810 to 0.1025
with interior difference unchanged at 0.3745. With Lighting on the boundary
value fell from 0.0508 to 0.0029 and interior difference was zero in both runs.
These are separate cases because lighting changes the network input.
The moving foreground test at 0.33 scale and reversed depth measured edge RMSE
0.007834 in both versions. Game capture, HDR and frame generation still need
visual verification.

### Fog Fast shader update

The final residual dispatch caches decoded edits, guide luma, depth and depth fade
in an 11×11 LDS tile per 8×8 workgroup. Each wave skips fog math only when
all active pixels have zero far-field weight. Oversized inputs retain direct
sampling. All 16 taps and FP32 calculations remain in the filter.

Vulkan timestamps on Z1 Extreme at 1130×470, scale 0.9, Lighting off,
24 measured frames after 8 warmup frames per run, alternating baseline and Fast.
The final residual dispatch took 1.124 to 0.978 ms on distant geometry and
1.124 to 0.837 ms on near geometry. These timings exclude other passes.
The fog fixture reported identical edge metrics. Among 30 saved motion and
peripheral compression outputs, 5 of 6,972,120 RGBA values differed,
with maximum absolute difference 0.000733 rounded up.

For an existing 0.7.1 Fog installation only replace
`dlssnr-amd/shaders/renodx/renodx_ditto_residual.spv`.

## Historical 0.5.4 integration

Starting source: `b0ec7532d579908727039ad46a323142714f6f1c`.
Reference: [DittoSR v0.5.4](https://github.com/Vancete/DittoSR/releases/tag/v0.5.4),
tag resolved locally to `b241aa43c45e11e3942a18dc1004dc9e5ba3ee3f`.
Work stays on local branch `feature/z1e-ditto-relight`; no push or release.
Only Linux/Proton RDNA3 Turbo is built. RDNA4 and Windows are outside this change.

## Lighting order toggle acceptance

Follow-up baseline: `6110320`. Add **Before NR** below Lighting, saved per layer
as `NRDittoBeforeNR`, default on to preserve the existing lighting order.

| Area | Required behavior and evidence |
| --- | --- |
| On | Relight -> NR encode/model -> existing resolve. Capture the actual model input and show the lighting change. |
| Off | NR encode/model -> resolve -> Relight -> output codec. Model input must match Lighting off. |
| Lifecycle | Switching order invalidates NR/reconstruction/lighting history; compare switched output with fresh stages. |
| Composition | Lighting runs once per layer, including multiple NR passes; preserve SDR/HDR encoding, alpha, Preprocess and bypass. |
| Compatibility | Saved/default selection, INI writer/parser and UI agree; pre-order output is unchanged. No vendor/learned shader or RDNA4 build. |
| Delivery | Local commit and updated OptiScaler package only; no push or release. |

## Acceptance matrix before implementation

| Area | Required behavior and evidence |
| --- | --- |
| Reference | Pin vendor sources to 0.5.4, retain MIT/BSD/CORTAO notices and distinguish adapted integration shaders. |
| Relight | Real AO/GI passes, including spatial/temporal filtering, half-size geometry-aware reconstruction and baked curve; never apply game exposure twice to encoded neural RGB. |
| Low model resolution | Reconstruct the neural edit against the full-resolution reference; use color and geometry at silhouettes, retain original texture and alpha. Test 25%, 33%, 50%, odd sizes and 100% bypass. |
| Motion | Camera motion, a moving thin colored object, disocclusion, reset/cuts, forward/reverse depth and multiple passes. Compare to the previous Ditto path and spatial transport. |
| Cadence | Existing causal temporal NR remains responsible for scheduled model calls; the reconstruction does not launch extra inference or depend on future frames. |
| Composition | Preserve SDR/HDR codec, strengths, preprocess, original jitter and per-feature/per-pass histories. Zero-strength NR still bypasses exactly. |
| Lifecycle | Initialize all sampled history, invalidate on reset/settings/resize/bypass, retire with existing GPU completion tracking; API/synchronization validation. |
| Controls | Replace the Ditto SR menu entry with Ditto Relight, preserve saved selection 4, expose AO/GI strength and a lighting toggle for comparison. |
| Build | Pinned dependencies; affected SPIR-V validation, native stage fixture, RDNA3 ASI build, protected learned-network/RenoDX source comparison. |

Relight is screen-space lighting, not a learned reconstruction network. Geometry
missing from both current guides and the low-resolution model cannot be invented.
Physical game/FG/HDR quality is qualified separately from procedural fixtures.

## Implemented path

Saved `NRLookUpsample=4` now selects **Ditto Relight**. Lighting defaults off;
when enabled with **Before NR** on (its default), Relight runs once on the full-size running reference before NR
encoding. Turning it off runs Relight once after all NR passes and their resolve,
before the output codec commits the result. It retains upstream's AO/GI,
depth/color mips, occluder LUT, sparse filter, separate lighting histories,
fused CACAO blur and baked curve. Its main/filter/history grid is half the
reference size, regardless of the model scale. Composition upsamples by depth
and normal. Full-size normals deliberately retain thin geometry; the optional
packed/half-size prepass is not selected. At 100%, lighting still runs while
the model's reconstruction histories are not allocated.

The SR component is adapted to reconstruct a **signed neural edit**, rather than
the entire neural picture. The low-size dispatch encodes `log2(N/P)` with a
bounded reversible mapping. DittoSR 0.5.4 accumulates this field with its new
reactivity envelope and stability history. A 4x4 joint bilateral transport uses
the current full-size color and depth, rejects other surfaces, clamps carried
edits to current matching evidence and rephases the result to the game's jitter.
It fills both `up_proxy` and `up_neural` for the existing full-size codec resolve.
Original texture/alpha are retained; missing model detail is not fabricated.
The redundant old full-size upsample is skipped, and log-ratios are computed
once at model size rather than for every output tap. FP16 edit/history storage
and approximate transport can change the picture; learned kernels are unchanged.

Each model pass has independent reconstruction histories. Lighting has one
history per stage. Cuts, settings, bypass and resize invalidate the appropriate
state. Disabling lighting retires its images under existing GPU completion
tracking. No queue, CPU history readback, wait or future-frame dependency is
added. NR's existing N=2–4 causal scheduler is unchanged. All new paths are
gated to RDNA3; RDNA4 keeps the previous v0.4.0 vendor shaders and host path.

## Controls

Choose a RenoDX layer, **Before the upscaler**, **Upsampling: Ditto Relight**,
and **Resolution scale: 0.25–1**. Disable **Follow render resolution** to use
that scale. In the **Ditto Relight** group, **Before NR** sits below Lighting.
On: the model receives the already-lit frame. Off: lighting follows the NR stack.
The layer placement remains Before the upscaler in both cases.
The per-layer key is `NRDittoBeforeNR = 1` (default on), and changing it resets
the relevant histories. Lighting controls AO/GI and the
upstream tone curve; disabling it retains guided neural reconstruction.
Lighting defaults off (`NRDittoRelight = 0`); an existing explicit setting is preserved.
Ambient occlusion, Global illumination and Samples are adjustable.

With a model resolution below the layer resolution, **Neural lighting**
(`NRReconstructionLight`) and **Neural detail** (`NRReconstructionDetail`)
adjust the coarse color/lighting and fine parts of the network edit separately.
Both range from 0 to 2, default to 1.25, and use 1 as the unamplified transport.
The extra edit is attenuated by surface confidence, motion and disagreement
between current and carried edits. **SR sharpness** (`NRDittoSharpness`) defaults
to 1 and sharpens the reconstructed edit with Ditto's RCAS pass; 0 disables
that pass. These controls work when Lighting is off and apply to the scaled
Ditto path, not the 100% bypass. They change the picture and cannot reconstruct
detail absent from the model input. See [adaptive edit validation](ADAPTIVE-NEURAL-EDIT.md).

The NR guide interface supplies no projection metadata. The explicit Vertical
FOV, Near plane and Far plane controls default to upstream's 60 degrees, 0.1
and 100000 view units. Match them to the game camera when needed. Metres per
view unit are unknown (assumed 1), so the AO distance fade is an estimate.
Relight is experimental screen-space lighting and changes tone intentionally.
Actual game/HDR10/PQ, DRS, OptiScaler SR and FG x4 presentation remain unqualified.

## Verification on 2026-11-23

Native tests ran on **AMD Ryzen Z1 Extreme (RADV PHOENIX)** with
Mesa 26.2.6-arch3.1. The procedural
Motion fixture uses 321x181, 20 frames, analytic identity/material-gain networks,
camera pan/rotation, an independently moving thin blue object and a cut.
These are transport oracles, not learned-model or game quality measurements.

With lighting disabled for an equivalent-image comparison:

| Model scale | Old Ditto SR RMSE | Guided edit RMSE | Old edge RMSE | Guided edge RMSE |
| --- | ---: | ---: | ---: | ---: |
| 25% | 0.018766 | 0.001446 | 0.064606 | 0.004035 |
| 33% | 0.017498 | 0.001742 | 0.059822 | 0.005348 |
| 50% | 0.014056 | 0.001396 | 0.046176 | 0.003962 |

The existing spatial edge-aware path at 33% gives 0.002491 / 0.008388. Forward
and reverse Z now give the same new scores. The old 25% run uses a forced
fixture extent; the previous UI exposed 33% as its minimum. Identity Motion
RMSE is at most 0.000486 and alpha error is zero. All 13 Motion cases run
exactly 20 analytic network calls, with no reconstruction-induced calls.
Lighting comparisons use separate oracles: AO and GI alone change pixels by
0.00366211 and 0.00341797 respectively, apart from the shared curve.

- Zero API/synchronization validation errors in Motion and the stage fixture.
- Stage fixture: SDR/HDR, 25/33/50/100%, true D32/subrect guides, odd sizes,
  two passes, inactive pass, Preprocess, sRGB, resets, ring reuse and live switches.
- Full-reference checker contrast 0.5; half-strength blend error below 0.0002;
  zero-strength HDR bypass exact; independent-pass drift zero. The dark checker
  (0.0001 / 0.002) retains 0.00190079 contrast with zero error. Ratio and guide
  floors match the original codec (1/1024 and 1e-8 respectively).
- Mixed v0.4.0/v0.5.4 shaders are rejected before dispatch by cbuffer-layout checks.
- All 15 Ditto/Relight SPIR-V files pass `spirv-val --target-env vulkan1.1`.
- Vendor HLSL/HLSLI match the pinned tag byte for byte. Original RenoDX,
  learned kernels, planner/calibration, causal NR runtime and Windows sources
  are unchanged. No golden was overwritten and no RDNA4 build was run.
- RDNA3 CPU/descriptor/presentation/QKV/paired-WMMA and generated INI checks pass.

Details and shader hashes: [validation record](DITTO-RELIGHT-VALIDATION.json).
Local logs and raw comparisons: `build/ditto-relight/`.

## Reproduce and install locally

```sh
bash fetch_deps.sh
NR_GPU=rdna3 bash linux/build/build_renodx.sh build/ditto-relight/shaders
g++ -std=c++17 -O1 -DNR_ARCH_RDNA3=1 -Itoolchain/Vulkan-Headers/include \
  -Ilinux/src/core -Ilinux/src/pe linux/test/dittosr_stage.cpp \
  linux/src/core/nr_renodx.cpp -lvulkan -o build/ditto-relight/stage
NR_RENODX_ROBUST=1 build/ditto-relight/stage build/ditto-relight/shaders
toolchain/glslang/bin/glslang -V --target-env vulkan1.1 \
  linux/test/ditto_relight_network.comp -o build/ditto-relight/network.spv
g++ -std=c++17 -O1 -DNR_ARCH_RDNA3=1 -Itoolchain/Vulkan-Headers/include \
  -Ilinux/src/core -Ilinux/src/pe linux/test/ditto_relight_motion.cpp \
  linux/src/core/nr_renodx.cpp -lvulkan -o build/ditto-relight/motion
NR_RENODX_ROBUST=1 build/ditto-relight/motion build/ditto-relight/shaders \
  build/ditto-relight/network.spv build/ditto-relight/motion-current
NR_GPU=rdna3 NR_ARCH=x86_64 NR_SHADER_PROFILE=z1-extreme-turbo \
  bash linux/build/build_asi.sh artifacts/ditto-relight/asi
bash linux/build/package_dittosr_update.sh artifacts/ditto-relight/asi artifacts/ditto-relight/update
```

The native fixture enables Float16 for Slang's half packing, as production NR
already requires. Enable `VK_LAYER_KHRONOS_validation` plus synchronization
validation for the API checks. Test tools/layers stay project-local.
The local update is for the OptiScaler ASI route on an existing RDNA3 0.0.9
installation. Replace the ASI and **all 15 shaders and four notices** together;
keep private models and OptiScaler. No automatic installation or publication.

## Local build receipt

Fully built from `e002d1275f577b74e1e04ae5a4e009ec3fd983d0` on 2026-11-23.
The OptiScaler ASI is x86_64 PE, exports InitializeASI, and has no static
Vulkan-loader or dynamic pthread import. Build target: RDNA3/x86_64/Turbo.

- Archive: `NR-Control-Ditto-Relight-0.0.9-z1e.1-4-ge002d12-x86_64-rdna3.tar.gz`.
- Size: 7,666,748 bytes.
- SHA-256: `41cf2fe8d19513ec7ccd6c4f323d780c898184130955551a6cbb8ea739ee837e`.
- Package audit: 27 files, no models/NVIDIA DLLs; all 15 shader hashes match
  the native API/Motion-qualified binaries, and all four notices are present.
- Archive, adjacent checksum and `manifest.json`: `artifacts/ditto-relight/update/`.
- Comparison plot: `build/ditto-relight/comparison.png` (procedural, not a game capture).
- Build log: `build/ditto-relight/asi-build.log`; package log: `build/ditto-relight/package.log`.

Implementation, checks and this receipt are saved as local commits on
`feature/z1e-ditto-relight`. No push, tag, release or automatic installation
was performed. Main and the published RDNA3 Z1 release remain unchanged.

## Before NR toggle verification

The toggle defaults on and is saved per layer as `NRDittoBeforeNR`. Tests on
Z1 Extreme captured the encoded texture at the actual model callback boundary:
with the toggle on, lighting changes that input; off, it matches Lighting off
exactly. All six SDR/HDR cases pass, including full resolution, reduced model
resolution, two passes and Preprocess. Switching both ways resets history and
matches a fresh stage. NR-off bypass remains exact. A separate nonidentity
model edit confirms that post-NR lighting consumes the model's result.

Motion passes for both orders. The 13 previously saved final frames match byte
for byte with Before NR on; their aggregate error scores are unchanged. One
additional 20-frame Motion sequence checks post-NR lighting. API/synchronization
validation reports zero errors. No shader, learned network or golden changed;
RDNA4 was not built. These remain procedural tests, not game qualification.

Evidence: [toggle validation](DITTO-BEFORE-NR-VALIDATION.json), local logs under
`build/ditto-before-nr/`. This follow-up remains local with an updated ASI package.

Updated local toggle package, built from `5beb3ab63b4fee89178cfa4fb7ba275e8d600751`:

- `NR-Control-Ditto-Relight-0.0.9-z1e.1-6-g5beb3ab-x86_64-rdna3.tar.gz` (7,666,137 bytes).
- SHA-256: `824f881e019f0036712fab57caacc62e5a0a097de15963a9f96fce1026129fbf`.
- Archive, checksum and manifest: `artifacts/ditto-before-nr/update/`.
- Audit: 27 model-free files, all 15 shaders match the previously qualified bytes;
  x86_64 ASI export/import and Before NR key checks pass.
- Build log: `build/ditto-before-nr/asi-build.log`. No push or publication.
