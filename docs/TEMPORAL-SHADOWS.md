# Temporal shadow experiments

Base 6eea0c9 (v0.1.1-z1e.5), Linux RDNA3 Turbo only. All five switches
default off. Keep the current full-pass cadence, model and optical flow path.

| Option | Acceptance check |
| --- | --- |
| AdaptiveChroma | Reject fewer one-code shadow fluctuations while retaining depth rejection |
| HybridLighting | Shift log-gain toward bounded additive edits near black, retain bright response |
| PhaseCorrection | Measure output against the last full pass per skip phase, release on invalid motion, cuts and lighting changes |
| AdaptiveFill | Prefer local compatible donors, never create detail trust. Requires HoleFill |
| BlendHistories | Mix validated histories with a preference for recent observations. Requires two histories |
| Integration | Round-trip all flags, validate both SPIR-V variants, test N=2..4, audit package and preserve default output |

## Controls and resources

NR Control > Network > Seamless temporal NR. INI keys belong in [Temporal].
Leave all five off for the baseline. For a combined trial enable all five with
HistoryFrames=2, HoleFill=1 and Interval=2. Flow is independent. Switching
experiments invalidates old image history without changing inference cadence.
Allow several full passes to warm up after a change.

PhaseCorrection stores one RGBA16F texel per model pixel per history bank.
The last full output and up to three distinct skip errors follow engine motion.
A repeated signed bias changes only the displayed skip output. An invalid guide,
large motion or changed shading discards the reference. HybridLighting uses the
same scale in the phase measurement and the lighting decomposition. Otherwise
a constant additive edit would itself appear to flicker when input changes.
The history ring has two or three banks, so the additional allocation is 16 or
24 bytes per model pixel while enabled, plus driver alignment. When disabled
only placeholder images are bound. No extra inference, dispatch or CPU readback.

Install the matching host and runtime folders together. Both single and paired
shaders change their descriptor counts and push offsets. The old host and
new host reject each other's shaders. RDNA4 and Windows are unchanged.

## Checks on AMD Ryzen Z1 Extreme (RADV PHOENIX)

- bash linux/test/check_temporal_pair.sh passed. With the experiments disabled
  all 63 output hashes matched 6eea0c9. Another 21 runs passed with all five
  options, two histories and Optical Flow Lite. The fixture uses analytic NR.
- At intervals 2, 3 and 4 the recurring injected shadow error on the green
  channel fell from 0.001001 / 0.001501 / 0.002001 to 0.000245 / 0.000373 /
  0.000506. One-code chroma noise, constant additive edit, local hole, depth
  rejection and compatible history mixing checks passed.
- Temporal INI round-trip under Wine passed 384 combinations. Cadence, port
  CPU checks, and all three installer INI defaults passed.
- Game presentation, HDR, FG and frame time remain unmeasured.
