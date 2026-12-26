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
