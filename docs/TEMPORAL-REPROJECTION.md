# Temporal reprojection quality

Use **Network → Temporal Reconstruction → Reprojection quality** or set
`ReprojectionQuality` in `[Temporal]`. The default is 0. All modes keep the
selected full NR interval and use the existing history images.

| Value | Behavior |
| --- | --- |
| 0 | Standard bilinear detail and the original lighting fill. |
| 1 | Adaptive fill. With HoleFill enabled, look for compatible lighting at radii 1, 2, 4, 8 and 24 pixels. Reject shadow crossings and incompatible midpoint depths. Limit donor color to ±0.12 stops per channel around neutral gain. |
| 2 | Mode 1 plus a four-tap Catmull-Rom correction along the axis with the largest fractional sampling error on skipped frames. Fade toward bilinear near diagonal half-pixel offsets. Reject unreliable history, depth boundaries and large brightness changes. |

Try 1 first. Mode 2 targets fine texture moving across fractional pixel positions.
It can add GPU time even if the visible improvement is small.

## Component checks on Z1 Extreme

Run `bash linux/test/check_temporal_pair.sh` for the repeated sinusoidal detail,
color fill, depth rejection, second transfer and halo checks. With 0.35 pixel
motion per frame horizontally and two histories, the third skip's absolute
detail error averaged 0.00640 with bilinear and 0.00178 with mode 2.

For the network comparison, use the 640 × 360 motion_scene.py fixture with
run_sequence, optimized Silver INT4, three layers, RUN_SEQUENCE_FG_EFFECTS=559,
RUN_SEQUENCE_RELEASE_MS=0, RUN_SEQUENCE_CUT=13 and RUN_SEQUENCE_REPROJECTION_QUALITY
set to each mode. Compare skipped frames from indices 1–12 against interval 1.
Values are mean absolute RGB error in 8-bit code values.

| Interval | 0 | 1 | 2 |
| --- | ---: | ---: | ---: |
| N2 | 0.62484 | 0.60446 | 0.60463 |
| N3 | 0.70373 | 0.67079 | 0.67090 |
| N4 | 0.75535 | 0.73405 | 0.73409 |

On the exposed-background mask alone, mode 1 changed error by +0.00051,
+0.00266 and −0.00513 respectively. These are synthetic real-frame checks.
Actual XeMFG output and game performance remain unmeasured.
