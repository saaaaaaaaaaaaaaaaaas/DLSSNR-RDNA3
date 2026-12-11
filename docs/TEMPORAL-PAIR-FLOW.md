# Two-history reconstruction and Optical Flow Lite

Source: `e9fdef5` (the accepted pre-ACR v0.1.1 RDNA3 baseline).
Scope: Linux RDNA3, Z1 Extreme, Turbo. Local work only; no package rebuild.
Learned kernels, precision, weights, Ditto Relight and peripheral transforms stay
in their existing domains. Flow compares pre-NR inputs at the model input extent.

## Acceptance matrix (before implementation)

| Feature | Intended behavior | Required evidence |
| --- | --- | --- |
| HistoryFrames=1, OpticalFlowLite=0 | Original reconstruction | Identical legacy shader bytes and GPU outputs |
| HistoryFrames=2 | Analyze t−1 and t−2; compose successive backward motion vectors | Moving detail, acceleration, occlusion and stale-history checks |
| OpticalFlowLite | Refine fine-detail coordinates only, retain engine motion for lighting | Known motion error improves; flat/static inputs do not drift |
| Flow resolution | 25%, 50%, 100% of NR input dimensions | Odd extents, finite results at every setting |
| Independent controls | INI/UI round trip; histories reset safely on changes | Config check, native GPU tests, PE compilation |
| Frame lifecycle | Real frames only; strict NR cadence; reset invalidates both histories | Cuts, invalid vectors, N=2/3/4; validation-layer run |
| Existing features | Relight, peripheral compression, INT4, Fast Interleaved preserved | Runtime integration checks; no learned shader changes |

Default: two histories, Optical Flow Lite off, flow resolution 50%. The baseline
comparison is one history with flow off. Optical flow is a local correction of
engine motion, not a replacement for engine motion or an interface to XeSS MFG.
Game-level shimmering, ghosting and performance still require user comparison.

## Implementation

The original 19-binding/60-byte shader ABI remains available unchanged. The
two-history/flow path uses a separate 27-binding/80-byte shader. Its reserved
push-constant gap makes an old host reject it if it is accidentally renamed to
`runtime_seamless.spv`. The flow pass has its own six-binding/48-byte ABI.
Both new pipelines are warmed during runtime construction, alongside the old
pipeline, so enabling flow does not compile a pipeline inside a game frame.

Three banks retain t-1 and t-2 while writing the current frame. Each bank keeps
its pre-NR color/depth guide, residual, tone, target, statistics and backward
engine motion. The older coordinate is `q2 = q1 + previous_motion(q1)`;
doubling current velocity would be wrong under acceleration. Surface confidence
and an age penalty let t-2 recover weak detail without mixing it into good t-1.
Lighting only uses engine coordinates, including its older fallback.

Optical Flow Lite averages luminance into a selectable grid, then runs two local
Lucas-Kanade iterations around engine motion. Centered log-luminance differences
remove constant exposure offsets. Texture, improvement, bounds, chroma and depth
checks reject unsupported corrections. The search is limited to two flow pixels
per axis. Edge-aware interpolation applies the correction to fine detail only.
Flat/static patches with matching engine motion skip iterative refinement.

Cuts invalidate both histories. Control changes retire the old allocations using
the runtime's existing GPU-use tracking. Inference cadence is never restarted or
expanded by optical flow, rejected history or a cut. Generated-frame callbacks
do not enter the history ring. Histories remain scoped to each Fast pass feature.
The algorithm operates in the existing model-input domain, including the
peripheral coordinate transforms already supplied by the RenoDX stage.

Memory per model-input pixel and feature, excluding Vulkan allocation alignment:
one history without flow = 136 bytes; two histories without flow = 208 bytes.
Flow adds approximately 24 bytes times the grid's pixel ratio (6 bytes per NR
pixel at 50% width/height). Flow off records no flow dispatch and allocates no
full flow grid; the extended descriptor set uses a one-pixel placeholder.

## Verification on Z1 Extreme

Pinned glslang 16.5.0, RADV PHOENIX; native Vulkan, no game execution.
`build/temporal-pair/` holds private inputs, binaries and raw logs. Models remain
private and are excluded from the update files and Git.

- All three modules pass SPIR-V validation. The original module is byte-identical
  to the source baseline. Original-host and new-host float-output hashes match
  on 21 sequences / 1008 real frames, with Lighting off and N=2/3/4.
- The same 21 photometry sequences pass with two histories and with two histories
  plus flow: exposure changes, oscillating gain, actual lighting changes, color,
  depth confidence, cuts and invalid vectors. Alpha stays exact.
- The GPU component oracle checks acceleration/composed t-2 motion, selective
  fallback, cuts, NaN vectors, odd 129x97 extents and all flow resolutions.
  With deliberately biased engine motion, RMS displacement error drops from
  1.2 model pixels to 0.532/0.152/0.685 pixels at 25/50/100%. Reconstructed-detail
  MSE ratios are 0.117/0.014/0.323 relative to flow off. Lighting projections are
  bit-identical with flow on/off; flat static inputs have zero correction.
- Real Small-model Motion (24 frames, 640x360) passes with one/two histories,
  every flow resolution, runtime/feature recreation and controls toggled during
  the sequence. Full NR and the one-history comparison have exact RGBA8 matches
  to the old runtime. FG x4 callbacks execute no NR.
- Fast Interleaved preset 1, passes=3, N=3 passes with flow. Relight before and
  after NR also passes with 50% model scale and peripheral compression; reverse
  depth is covered. Vulkan synchronization validation reports no errors.
- The PE configuration parser/writer round-trips all 12 control combinations
  under the existing project-local Wine prefix. All three installer INIs contain
  matching defaults. The complete RDNA3 ASI builds; ImGui ABI checks pass.
- All 16 freshly compiled RenoDX/Relight SPIR-V modules match the accepted package
  byte for byte. Learned shaders, graph/planner, weight formats and Windows
  sources are unchanged. Network golden suites were not rebuilt for this change.

Motion RGB RMSE relative to full NR is essentially unchanged on this scene with
accurate engine vectors: original 1.12667, two histories 1.12681, flow 50% 1.12607
8-bit code values. The biased-motion oracle shows the intended benefit; this is
not evidence of a large general image-quality improvement or game qualification.

GPU timestamps, validation off, three runs in alternating order, frames 6-23:

| Mode | Median reconstructed frame, ms | Observed range, ms |
| --- | ---: | ---: |
| Original: one history, flow off | 3.073 | 3.073-3.084 |
| Two histories, flow off | 3.163 | 3.153-3.173 |
| Two histories, flow 25% | 3.644 | 3.060-3.657 |
| Two histories, flow 50% | 3.709 | 2.824-3.766 |
| Two histories, flow 100% | 3.874 | 3.174-4.279 |

Clocks and power were not fixed; these are fixture costs, not game FPS or a
reliable ranking of flow resolutions. At small scales, 50% also suppresses some
matching noise and performed best in the biased-motion oracle. Game shimmering,
ghosting, HDR and XeSS MFG presentation still need user A/B testing.

## Controls and local testing

NR Control > Network > Seamless temporal NR:

```ini
[Temporal]
HistoryFrames = 2
OpticalFlowLite = 0
OpticalFlowResolution = 50
```

For the original reconstruction select one history and disable flow. For the new
flow comparison keep two histories and toggle flow, starting at 50%. Resolution
is a percentage of NR input width/height, not of the game display resolution.

Run `bash linux/test/check_temporal_pair.sh` for targeted shader/GPU checks.
The validation layer needs both its `VK_LAYER_PATH` and shared library path:

```sh
export LD_LIBRARY_PATH="$PWD/toolchain/ditto-validation/usr/lib"
export VK_LAYER_PATH="$PWD/toolchain/ditto-validation/usr/share/vulkan/explicit_layer.d"
export VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
export VK_LAYER_VALIDATE_SYNC=1
export VK_LOADER_LAYERS_DISABLE='~implicit~'
bash linux/test/check_temporal_pair.sh
```

`run_sequence.cpp` exposes `RUN_SEQUENCE_HISTORIES`, `RUN_SEQUENCE_FLOW`,
`RUN_SEQUENCE_FLOW_RESOLUTION`, `RUN_SEQUENCE_TEMPORAL_TOGGLE`,
`RUN_SEQUENCE_RELIGHT` and `RUN_SEQUENCE_RELIGHT_AFTER` for Motion integration.
No package/release was rebuilt or published. The local update directory contains
only the ASI, matching runtime modules and copy instructions for an existing
v0.1.1 Z1 Turbo installation.

The subsequent `v0.1.1-z1e.5` release includes these runtime changes, all three
matching reconstruction/flow modules, the NR Control options and INI defaults
in the full RDNA3 Turbo package.
