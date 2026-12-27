# Extrapolation and Temporal Reconstruction on Z1 Extreme

The sequence harness accepts RUN_SEQUENCE_EXTRAPOLATION with a pass count
and RUN_SEQUENCE_HALO_LIMIT=1 to enable the limiter. Leave the second
variable unset to disable it. Supply RUN_SEQUENCE_FAST_SHADERS as for
Interleaved. The fixture uses Fine 0. The previous Interleaved scheduling
change has no effect here.

24 synthetic motion frames at 512x288, cut at 13, Silver Ultra Wide,
intensity 1.89, N2. All four FG effects forced on at strength 1 with
generated-frame notifications. No actual frame interpolation. Each N2 run
used 12 full evaluations and 12 reconstructions. Compare against the same
settings running NR on every frame. Error units follow INTERLEAVED-CADENCE.md.

| Extrapolation | Halo limit | RGB MAE | Mean jump | Peak jump |
|---|---|---:|---:|---:|
| 1 | off | 1.978 | 1.160 | 2.383 |
| 4 | off | 5.242 | 3.018 | 6.482 |
| 4 | on | 4.755 | 2.737 | 5.785 |

The limiter changes full NR too. Against the original unlimited full
reference, limited N2 RGB MAE increases to 5.724. With Extrapolation 4
and no limiter, disabling prediction alone gave 3.009 mean jump. Turning
all four effects off gave 3.113. Keep these comparisons separate from
in-game assessment of perceived flicker.

## Release

The slider uses a per-feature monotonic clock. Each real evaluation moves
the filtered RGB log gain toward the latest full target by a fraction
1 - 10^(-elapsed_ms / ReleaseMs). On reliable surfaces this takes precedence
over the existing tone response and prediction. Surface rejection, cuts
and large input changes keep their normal handling. Detail and network
history are untouched. No additional image or dispatch is needed.

The Vulkan step test covers 30, 60 and 120 real frames/s at N2, N3 and N4
with one and two histories. With ReleaseMs=100 the red channel moved from
0.25 toward 0.5 and reached 0.4662–0.4664 after 100 ms (0.25 * 2^0.9).
The test also covers a falling green channel and a reset.

The same 24-frame motion test used a synthetic 60 Hz clock instead of
wall time for the offline runner. All settings kept 12 full and 12 reused
frames. With release off, all 24 FP16 outputs matched the old build.

| Release ms | RGB MAE | Mean jump | Peak jump |
|---:|---:|---:|---:|
| 0 | 5.242 | 3.018 | 6.482 |
| 60 | 5.288 | 2.998 | 6.474 |
| 100 | 5.576 | 2.949 | 6.257 |
| 150 | 5.849 | 2.941 | 6.028 |
| 250 | 6.214 | 2.940 | 5.788 |

Longer times reduce peak jumps at the cost of higher error against the
current full NR frame. Live game and XeMFG testing remain pending.
