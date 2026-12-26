# Local Ultra profiles for RDNA3

Based on v0.1.2-z1e.9 (2b2683b), Z1 Extreme, RADV PHOENIX. These
build options leave the release defaults alone. They use the same weight
layouts, layer counts and INT4 tables. The Temporal and ViT shaders stay
byte-identical. There is no MLP pruning.

Run `bash linux/test/check_ultra_speed.sh` to build all profiles and
compare the set of changed files. The script validates the changed binaries
with spirv-val. It writes to build/ultra-speed.

- Small FP8 Optimized Ultra, `--small-ultra-speed stream`. The six persistent
  Swin encoder and decoder kernels consume each MLP expansion group directly
  and broadcast the wave ID. This retains the stock rounding points.
- Small FP8 Optimized Ultra, `--small-ultra-speed wide`. Extend streaming to
  C64/C128/C256 Swin and keep clamped FP16 at their e4m3 rounding points.
  This changes pixels. The Small-specific ViT INT4 path stays intact.
- Silver Ultra, `--ultra-wide-speed mixed` with `--ultra-f16-widths 64 128 256`.
  Start with Wide Compact. Stripe LDS in the C128 decoder only. Consume
  pairs of INT4 expansion fragments in the C256 encoder and decoder.
  The three affected shaders preserve the order of products in each sum.

## Measurement

The Vulkan graph harness in linux/test/bench_rdna3.py uses the same
1920x1080 source from the 310.8.0 verification set, resized for 720p.
Each process warmed up twice. Silver used four alternating rounds of nine
timed passes. Small used three alternating rounds of ten passes at 720p and
eight at 1080p. Times are medians of process timings for the full neural
pass. The game, frame generation and Temporal reconstruction are outside
these measurements. No power or clock settings were changed.

| Profile | 720p ms | 1080p ms | 1080p RGB PSNR vs NVIDIA |
| --- | ---: | ---: | ---: |
| Small Ultra Turbo | 30.596 | 66.338 | 39.69 dB |
| Small Stream | 29.698 | 63.321 | 39.69 dB |
| Small Wide | 28.717 | 62.296 | 38.26 dB |
| Silver Wide Compact | 51.756 | 108.870 | 41.03 dB |
| Silver Mixed | 51.291 | 108.517 | 41.03 dB |

Small Stream and Silver Mixed matched their respective baseline float
outputs byte for byte in every trial. Small Wide differed by 47.32 and
47.96 dB RGB PSNR against Small Turbo at 720p and 1080p. The last column
compares clamped, rounded RGB8 against the matching NVIDIA PNG for Small
(310.9.16) or Silver (310.8.0). One image cannot establish typical quality.

Prefer Stream. Mixed is experimental. Its median savings are small relative
to clock variation and some individual runs were slower. Changing workgroup
counts alone produced inconsistent timing and is excluded.

The generic RDNA3, Small and legacy INT4 checks already differed from
repository goldens before the changes. Layer checks matched. Recompiling
the generic and legacy profiles after the change gave identical shader
binaries. No golden was updated. The new profiles are separate opt-ins.
