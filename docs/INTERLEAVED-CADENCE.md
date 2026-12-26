# Temporal Reconstruction with Interleaved Fast Passes

Local ASI test based on v0.1.2-z1e.9. The prior slot offset covered only
N2 with odd slot counts. At N3 with two slots, for example, both slots
skipped their first two visits, yielding four reconstructions followed by
two full NR evaluations.

For coprime slot count S and interval N, each slot has one visit on an
N-frame boundary in each block of S*N frames. Start its counter at the
phase that selects this visit. Each slot still runs full NR once in N
visits. Counts over partial cycles can differ. Resets can visit all slots
at once and restart the visit order. The phase is initialized only once.
When S and N have a common factor, only a subset of slots would reach
those boundaries. Keep the previous schedule for those pairs.

## Validation

The CPU test checks N2 through N4 with 2–8 slots over ten cycles.
The Vulkan fixture used Silver Ultra INT4 on Z1 Extreme, 24 motion frames
at 512x288 with depth, a cut at frame 13, network history on, Interleaved
preset 1 and three generated-frame notifications per frame. The reference
runs Interleaved at interval 1 with the same slot count. No interpolator
or game ran. The final runner matched the prototype's FP16 outputs on the
three changed cases and the baseline on 3 passes with N3.

RGB MAE uses a 255 scale. Jump measures the frame mean absolute change in
motion-compensated luma error against the reference, excluding the cut,
offscreen samples and newly exposed pixels. Peak is the worst frame mean.

| Passes / interval | Full evaluations each | RGB MAE before → after | Jump before → after | Peak before → after |
|---|---:|---:|---:|---:|
| 2 / N3 | 10 | 2.475 → 2.138 | 0.871 → 0.758 | 2.122 → 1.991 |
| 3 / N4 | 9 | 4.115 → 3.358 | 0.896 → 0.854 | 1.987 → 1.707 |
| 4 / N3 | 12 | 4.181 → 3.433 | 0.888 → 0.881 | 1.620 → 2.071 |

The four-pass peak regressed at frame 10. Prefer two passes at N3 or
three at N4 for the first game test. Other N3/N4 combinations with
5–8 passes have scheduling coverage only.
