# Temporal quality experiments

Base 74586e4, RDNA3 Linux Turbo. Keep the original cadence, current alpha,
unmodified learned kernels and existing shadow switches. All new defaults off.

| INI key | Acceptance criteria |
| --- | --- |
| TemporalDetail | Bounded Catmull-Rom detail reprojection, local high frequency response |
| ReactiveMask | Reduce unstable detail on local changes without discarding stable lighting |
| VarianceClipping | Limit luma and chroma outliers independently on skipped frames |
| MotionRefinement | Validate nearby motion against depth, color and available older guides |
| DetailRecovery | Infer bounded detail from nearby compatible edits on rejected surfaces |
| GlobalPhase | Detect recurring full/skip differences in brightness, color, contrast and fine energy |
| MultiScale | Quarter, half and full resolution residual bands with separate responses |
| Regression | Match existing disabled hashes, test individual and combined modes on GPU, measure skip time, verify package ABI |

## Use and scope

Open NR Control > Network > Seamless temporal NR. The seven new switches
work with one or two histories. Optical Flow Lite is optional. Each change
invalidates the old reconstruction history and preserves the inference cadence.
Allow several full passes before comparing results. Install the ASI and all
runtime adapters together. The descriptor and push layouts have changed.

TemporalDetail falls back to validated bilinear samples near disocclusions.
ReactiveMask estimates local changes relative to neighboring exposure changes.
It cannot identify game materials. DetailRecovery estimates a local RGB response
from compatible edits and applies the result only to the displayed image.
MotionRefinement borrows compatible engine velocities and tests older guides
when available. GlobalPhase tracks luminance, chroma magnitude, two-axis
contrast and diagonal detail in 2x2 neighborhoods independently for each skip.
With PhaseCorrection active the two controls share the luminance range.

MultiScale uses a quarter-resolution base and a half-resolution difference
band. The full-resolution residual retains high frequencies. Filter strengths
are 0.68 and 0.38 before confidence gating. Both bands use exposure-normalized
edits. The spatial correction is combined at half resolution and upsampled once.
MultiScale, GlobalPhase and MotionRefinement allocate additional GPU memory.
At 1280x720 with two previous histories these three together use approximately
60 MiB extra per feature before driver alignment. Existing PhaseCorrection
allocations are separate. No extra neural evaluation or future frame is used.

## Synthetic measurements

AMD Ryzen Z1 Extreme, RADV PHOENIX. GPU timestamps on the reconstructed
phase only, 1280x720 procedural texture, subpixel motion, N=2, two previous
histories and flow off. Median of three run medians, 11 timed skips per run.
GPU clocks and power were not locked. These are not total frame times.
Reproduce after bash linux/test/check_temporal_pair.sh with
build/temporal-pair/temporal_quality build/temporal-pair/runtime 0 31 607 735 4064 4095
and repeat in reverse order.

| Mask | Configuration | ms |
| --- | --- | ---: |
| 0 | Experiments off | 3.80 |
| 31 | Five shadow controls | 4.76 |
| 607 | Shadows, ReactiveMask, DetailRecovery | 5.47 |
| 735 | Same plus VarianceClipping | 5.88 |
| 2048 | MultiScale alone | 8.10 |
| 4064 | Seven frame-wide controls | 12.41 |
| 4095 | All twelve | 13.43 |

The seven isolated analytic fixtures pass with one and two histories.
The combined configuration with flow passes the 21 residual stability checks.
The Wine INI test covers all 49,152 combinations of switches, history count,
flow and flow resolution. Game presentation, HDR and frame generation remain
unverified. Test the expensive modes individually before combining them.

## Comparison profiles

The profiles directory contains INI fragments. Merge their keys into the
existing [Temporal] section. Preserve other settings and model selection.
Baseline switches all experiments off. Shadows selects the original five.
Light adds ReactiveMask and DetailRecovery to Shadows. Balanced also enables
VarianceClipping. Frame-only isolates the seven new functions. All-on enables
all twelve. All profiles use two histories, Interval=2 and OpticalFlowLite=0.

The final disabled runs matched all 84 hashes from the previous build,
including the five shadow switches with flow enabled. The 14 individual
quality checks include odd-sized images and history invalidation. These
controlled tests do not establish a general quality gain in games.
