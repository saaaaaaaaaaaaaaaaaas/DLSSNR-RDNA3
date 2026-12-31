# Fixed-cadence Temporal stability for frame generation

This local experiment changes the reconstructed inputs to a frame generator.
The generator still owns interpolation. Full NR runs on the original N2, N3
or N4 schedule. The stability filters reuse existing images, statistics, push constants and
dispatches. When NetworkHistory is enabled on non-8-bit targets at intensity 1
without Style grading, an additional full-frame blit writes the stabilized
full-frame composition back into the network history anchor so Pre/Post history
stays aligned with SeamlessHistory; INT4 layers are unchanged.

## Setup

New installations use Auto, strength 1.0, Release 100 ms and two histories at N2.
Apply XeFG motion settings in Temporal Reconstruction restores the motion preset
while keeping the selected interval and depth capture. Explicit INI values take
precedence. Missing keys inherit the new defaults. Auto gates the seven FG effects.
The shadow guards, native filters and Release also apply without FG.
Use Manual (FGMode=1) to test with or without FG. Auto (FGMode=2) needs fresh
XeSS MFG provider reports through the OptiScaler NGX hook. It scales strength
by the requested number of generated frames divided by three, capped at one.
Use Manual if that provider is unavailable. The requested multiplier can
differ from the number of frames actually presented.

Use the same camera path with a fixed Interval and model. Start with the
existing settings and change only these keys under [Temporal].

```ini
FGMode = 1
FGStabilityStrength = 0.65
DetailContinuity = 1
AdaptiveNRTransition = 1
DisocclusionProtection = 1
TemporalPrediction = 0
```

- DetailContinuity restores some display contrast as confidence declines
  on a compatible input. It never promotes the confidence stored in history.
- AdaptiveNRTransition softens rapid lighting and detail refreshes when
  motion-compensated input and prior surfaces agree.
- DisocclusionProtection attenuates weak detail at velocity discontinuities.
  With HoleFill, it also uses depth, color and local gain variance to select
  donors for newly visible surfaces. Filled regions retain zero detail trust.
- TemporalPrediction uses two consistent slopes across three full lighting
  targets. It caps the projected log gain, rejects reversals and resets at cuts.
  Only the lighting field receives the prediction.

Set FGMode=0 for the control. The strength is quantized to 63 increments.
Changing effective options invalidates the reconstruction history. Allow it
to warm up before comparing. No adaptive interval or extra inference is used.

## Additional controls

Expand **Frame generation** for mode and strength. **Apply XeFG motion settings**
selects automatic detection, strength 1, 100 ms release, two histories and
mask 815 (the original four plus motion-compensated release, temporal
derivative limiter and adaptive darkening limit). Individual switches remain in the INI.

The moving 512×288 test used 24 real frames with Silver Ultra, Ditto 90%,
four-pass extrapolation, stage intensity 2.41 and the local OptiScaler
dlssg-to-xefg provider under Wine. Three generated frames per real frame
were compared to generated frames from full NR after two warmup frames.
Mean absolute luma error in 8-bit units was 4.9281 / 4.8964 / 4.8960 at N2
and 5.9531 / 5.8663 / 5.8656 at N3 for masks 0 / 1023 / 559 respectively.
The small differences between the last two do not establish a general
advantage for either setting. This test excludes game SR and presentation.

| INI key | Test mask | Effect |
|---|---:|---|
| BackgroundLightingCache | 16 | Recover tone from t-2 using neighbouring background motion when t-1 is unavailable. Requires two histories, depth validation and HoleFill. |
| MotionCompensatedRelease | 32 | With Release above zero, respond faster to chroma changes and slower to dark lighting changes on coherent surfaces. |
| DarkRegionConfidence | 64 | Relax chroma rejection for low absolute noise with consistent motion. |
| BidirectionalMotionValidation | 128 | Estimate inverse motion from backward vectors, check for collisions and reduce detail confidence. Two histories enable the previous vector check. |
| TemporalDerivativeLimiter | 256 | Bound frame-to-frame changes in log lighting and chroma gain when input and motion agree. |
| AdaptiveDarkeningLimit | 512 | Attenuate uncertain darkening on reconstructed frames before final composition. |

Use mask 15 for the original four switches or 1023 for all ten. All the
measurements below predate the additional controls.

## Test method

Run the Vulkan sequence fixture on a locally installed model. The runner must
be compiled with RDNA3 and INT4 support. For Silver Ultra, enable the project's
Vulkan INT4 layer for the test process if the driver needs it. Use a fresh
output directory for each run.

```sh
DLSSNR_MODEL=CC_SILVER_AARDWOLD_OPTIMIZED RUN_SEQUENCE_LAYERS=3 \
python3 linux/test/score_fg_temporal.py build/fg/seq build/fg/inst build/fg/recheck \
  --width 1280 --height 720 --intervals 3 2 4 --masks 15 7 0
```

Motion renders 24 real frames with exact backward vectors, depth, moving
silhouettes, a camera cut, invalid vectors and a static tail. The harness
inserts three generated-frame notifications per real frame and checks that
they leave inference counts unchanged. It does not render XeMFG frames.
The reference runs full NR on every real frame. Measure FP16 RGB errors in
units of 1/255. For each transition, subtract the reprojected previous luma
error from the current luma error and average absolute differences. Exclude
the cut, invalid coordinates and newly exposed pixels from this metric.
Report newly exposed RGB separately. Edge error measures horizontal luma
gradient error where the reference gradient magnitude exceeds 0.05.
Times are median GPU timestamps for the entire recorded frame after the
first four frames. Short runs on an APU are sensitive to clock variation.

## Z1 Extreme, Silver Ultra Wide INT4, 1280×720

One sequence per configuration, stock Temporal settings except for Interval
and the switches shown. Surface, transition and all are independent profiles
in the local archive. The tables compare transition (mask 7) and all (mask 15)
with off (mask 0). A negative percentage is lower error. All columns except
timings are absolute errors, with percentage changes for the phase table.

| N | Profile | RGB MAE | Luma jump | Exposed | Edge | Skip ms | Full ms |
|---|---|---:|---:|---:|---:|---:|---:|
| 2 | Off | 0.5085 | 0.2876 | 1.3567 | 2.5561 | 5.0338 | 104.0770 |
| 2 | Transition | 0.5105 | 0.2789 | 1.3264 | 2.6000 | 5.1490 | 102.8503 |
| 2 | All | 0.5111 | 0.2799 | 1.3264 | 2.5980 | 5.1005 | 103.0657 |
| 3 | Off | 0.6765 | 0.3101 | 1.6412 | 3.7315 | 5.0221 | 103.4750 |
| 3 | Transition | 0.6729 | 0.3052 | 1.6230 | 3.7564 | 5.2730 | 103.7805 |
| 3 | All | 0.6729 | 0.3054 | 1.6230 | 3.7554 | 5.1403 | 102.9557 |
| 4 | Off | 0.8879 | 0.3151 | 1.8779 | 5.2361 | 5.2659 | 102.7125 |
| 4 | Transition | 0.8896 | 0.3130 | 1.8571 | 5.2612 | 5.2649 | 102.8547 |
| 4 | All | 0.8896 | 0.3131 | 1.8571 | 5.2611 | 5.3989 | 103.1227 |

| N | Profile | Return to NR | First skip | Second skip | Third skip |
|---|---|---:|---:|---:|---:|
| 2 | Transition | -6.27% | +1.68% | — | — |
| 2 | All | -6.11% | +2.29% | — | — |
| 3 | Transition | -5.48% | +3.96% | -0.11% | — |
| 3 | All | -5.53% | +4.25% | -0.10% | — |
| 4 | Transition | -2.23% | +1.06% | -0.17% | -0.08% |
| 4 | All | -2.24% | +1.21% | -0.10% | -0.18% |

## Interpretation and regressions

All four switches lowered return-to-NR error and exposed RGB error at each
interval. The first skip got worse in every case. At N3 the mean luma jump
fell by 1.53% with all switches and 1.58% without prediction. Mean RGB error
rose slightly at N2 and N4, and horizontal edge error rose in all cases.
Start with the transition profile for motion. Compare prediction separately
on gradually changing illumination. On a controlled linear log-light ramp
with N3, prediction reduced mean absolute error from 0.002493 to 0.001850
in linear RGB with either history count. This test isolates a favorable case.

The Vulkan checks covered one and two histories, Optical Flow Lite, cuts,
invalid vectors and residual stability. Strength zero with all toggles set
matched the original runtime shaders byte for byte across 24 FP16 outputs
at 512×288 N3. The INI round-trip test covered 98,304 combinations.
The OptiScaler ASI was cross-compiled with INT4. Actual game playback,
automatic provider detection, HDR and the generated frames need live testing.

## N3 timing repeats

Median of three per-run medians. Excluded one additional round that
overlapped the Vulkan regression suite. Clocks were not locked.

| Mask | Skip ms | Full ms |
|---|---:|---:|
| 0 | 5.140 | 103.442 |
| 7 | 5.214 | 103.781 |
| 15 | 5.293 | 102.956 |

## XeMFG x4 contour follow-up

Use Apply XeFG motion settings on the Contour ASI. MotionCompensatedRelease
requires ReleaseMs above zero. Smooth uses elapsed time multipliers of 2.0 on
refresh and 1.65 on reuse in the coherent motion branch. Quick uses 2.5 and
1.0. Release is now a nominal response time in this mode. No extra inference,
dispatch, resource or change to the model history is needed.

The earlier test harness used zero-based multi-frame indices and sometimes
duplicated a phase. Supersede the earlier XeFG numbers with the matched reruns
below. Set MultiFrameCount to 3, MultiFrameIndex to 1, 2, 3 and explicit
FrameInterpolation.InterpolationTime to 0.25, 0.5, 0.75. Check the evaluation
status and the difference between successive phases for each moving clip.

Three procedural 24-frame sequences (forward run, swinging arms, motion with
a cut), 512×288, Silver Ultra, Ditto 90%, Extrapolation 4, intensity 2.41,
fixed 60 Hz input clock, 100 ms release, mask 559. Discard two warmup frames.
Compare source luma to Full NR and generated luma to the same phase of Full NR
processed by the OptiScaler dlssg-to-xefg DLL under Wine. Luma MAE in 8-bit
units averaged equally over scenes. XeFG columns average all three phases.

| N | Contour source / XeFG | Smooth source / XeFG | Quick source / XeFG |
|---|---|---|---|
| 2 | 5.485 / 5.553 | 4.995 / 5.080 | 4.933 / 5.017 |
| 3 | 5.753 / 5.821 | 5.449 / 5.547 | 5.418 / 5.526 |
| 4 | 6.055 / 6.141 | 5.802 / 5.872 | 5.776 / 5.837 |

Smooth reduces frame-to-frame variation of the source error relative to Quick
at all three intervals. Relative to Contour the variation rises slightly at N3
and N4. Game presentation, HDR, live SR and actual latency remain untested.
