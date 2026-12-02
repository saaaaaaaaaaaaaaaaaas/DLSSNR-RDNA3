# Silver Ultra: measured experimental shader variants

Silver Ultra on the Z1 Extreme can run approximately 2.5% faster with the
conservative variant, or 3.7–3.9% faster with FP16-wide. The successful change
retains saturated FP16 at software FP8-rounding boundaries in selected Swin
blocks. Existing Ultra INT4 layers and model weights remain unchanged. Output
changes, so both variants are opt-in candidates for visual review.

Source checkpoint `1509b06c79ceeda15061ce287a45ca072475d5f8`, RDNA3 Turbo
Temporal; actual AMD Ryzen Z1 Extreme / RADV PHOENIX, Mesa 26.2.6-arch3.1.
Only Silver Ultra was optimized. No game installation or default preset was
replaced. Work and private calibration data remain in the isolated benchmark
checkout. Its shared Git administrative directory is unavailable; selected
implementation and rejected research are preserved as separate source patches.

| Area | Evidence |
| --- | --- |
| Performance | Three alternating processes per case, eight warmup passes and 20 timed passes, matching recorded GPU clocks; full neural pass at each stated extent. |
| Existing outputs | Default control frames before/after are bit-identical at 1080p, 1440p and 4K; default shader binaries are unchanged. |
| Quality | Deterministic finite outputs, native PNG pairs, fixed crops and automatically selected largest-error crops; raw and display PSNR and SSIM recorded. |
| Motion | 24 procedural moving frames, both every-frame NR and interval 2, cut, invalid motion, depth and simulated FG x4; actual Ultra selection verified. |
| Baseline references | Existing goldens were not modified. Candidate outputs have separate hashes and comparisons to current Ultra. |
| Delivery | Model-free shader overlays, source patches, rollback shaders and screenshot comparisons. |

| Variant | 1280x720 | 1920x1080 | Time reduction, 720p / 1080p |
| --- | ---: | ---: | ---: |
| Original Ultra | 74.693 ms | 156.722 ms | reference |
| Conservative: C64/C128 rounding retained as FP16 | 72.815 ms | 152.728 ms | 2.51% / 2.55% |
| FP16-wide: C64/C128/C256 | 71.967 ms | 150.669 ms | 3.65% / 3.86% |

These times cover one complete neural pass, including its conversions and
synchronization. They exclude pipeline creation, the rest of the game and
multi-pass composition. At a lower model processing extent, use timings at
that extent. These are not measured game FPS gains. The three active-kernel
sets in the 720p prototype were checked against their canonical builds;
the selected wide build has identical bytes for all 31 active kernels.

All experimental FP16 boundaries preserve the +/-448 saturation. FP16 storage
was already used for the RDNA3 twin arenas, so the variants change rounding
work rather than doubling tensor allocation. The build option applies after
Ultra's model overlay and includes derived pipelines and temporal variants.
It is rejected outside `rdna3 --ultra`; omitting it preserves the old build.

The native comparison captures are actual GPU outputs from repository game
images, not newly captured live game sessions. Two natural images were
checked: Tomb Raider and Witcher 3. The latter was used for the rejected INT4
calibration, but the selected FP16 variants perform no fitting or calibration.

| 1080p agreement with current Ultra | Conservative PSNR / SSIM | FP16-wide PSNR / SSIM |
| --- | ---: | ---: |
| Tomb Raider | 47.07 dB / 0.997764 | 45.87 dB / 0.997548 |
| Witcher 3 | 49.69 dB / 0.995203 | 48.89 dB / 0.994875 |

PSNR above uses RGB float output and peak 1; SSIM uses displayed RGB8.
On the matching independent Tomb Raider NVIDIA reference, displayed PSNR is
41.63 dB for original Ultra, 41.48 dB for conservative and 41.03 dB for wide.
SSIM to that reference is respectively 0.994539, 0.994685 and 0.994584.
Different metrics favor different aspects of the image; this is not a
lossless optimization or an independent quality acceptance. Review both the
native pairs and the crops. The difference map multiplies absolute RGB
error by 8; crop enlargement uses nearest-neighbor pixels.

Screenshots live under `artifacts/silver-ultra-review/`:

- `1080p-conservative/`: the more faithful candidate, full PNG pair, side-by-side, fixed and largest-error crops, difference x8, metrics.
- `1080p-wide/`: the faster candidate with the same comparisons.
- `720p-wide/`: the native 720p comparison.
- `witcher-wide/` and `witcher-conservative/`: the second natural scene.
- `motion/`: full-color animated PNG comparison, selected frame PNGs and per-frame metrics.
- `rejected-int4/`: the failed new C64/C128 INT4 candidate, clearly labeled as rejected.

The motion checks run the actual optimized original-model network, Ultra
layers and INT4 enabled (`network_selected 0 experimental 0 optimized 1
layers 3 int4 1`). All four 24-frame runs completed. With interval 2, each
has 12 full NR passes and 12 reconstructions, zero unexpected cadence events,
and no NR execution on generated FG frames. Alpha is identical. Mean RGB
RMSE versus original Ultra is 0.00448 at interval 1 and 0.00416 at interval 2;
worst per-frame displayed PSNR is 43.63 and 41.72 dB respectively. This is a
short procedural stress sequence, not evidence of game-specific ghosting or
long-run HDR stability.

Additional INT4 was tested rather than assumed to help. Inputs to ten encoder
C64/C128 layers were captured from their actual FP16 twins with arena reuse
and persistent folding disabled. An experimental calibration tool fits
activation ranges, solves a damped linear correction against quantized
inputs, and uses Hessian error feedback to quantize weights. New recovery
tables and private weights are generated locally. All ten recovered matrices
and their scales matched an independent packing check exactly. The C64
prototype also reserves enough LDS so its nibble copy cannot overwrite the
original input buffer.

| Additional INT4 prototype, 720p | Median pass | RGB PSNR to original Ultra |
| --- | ---: | ---: |
| C128 encoder expansion | 74.622 ms | 41.94 dB |
| C64 and C128 encoder expansion | 75.397 ms | 33.22 dB |

The C128 result is within the original timing spread; C64/C128 is slower and
changes the image substantially. Neither is delivered as a recommended
shader overlay. This rejected one-image fit does not prove that all possible
C64/C128 INT4 kernels or calibrations fail. Raw captures, fitted recovery
data and private model files stay outside source patches and review archives.

A queue diagnostic using `NR_STRAG_PCT_ENV=0` did not complete warmup with the
existing compiled queue implementation. Its own process was terminated, no
timing from that case was accepted, and a correct GPU WMMA probe passed
immediately afterwards. A single preliminary barrier-only sample was also
excluded from final statistics. The delivered variants retain normal queue
and tile-counter settings.

The required control suite `check_rdna3.py` was run before and after. Both
runs report an already present stored-golden mismatch at 1080p (59.0 dB),
with CLOSE at 1440p/4K. This suite therefore does not have a passing golden
verdict on this checkout/driver. However, all three actual before/after
RGBA8 files match exactly, all per-layer hashes remain identical, both
exhaustive rounding tests report zero errors over 2^32 inputs, the 65536-input
quantizer and 256-code decoder tests pass, and the WMMA lane test passes.
Default generic and Ultra SPIR-V checks match; all 158 candidate SPIR-V files
validate for Vulkan 1.3. No golden was regenerated to hide the old mismatch.

Build either variant from the worktree root:

```bash
# Conservative
python3 linux/build/build_network.py rdna3 --ultra \
  --profile z1-extreme-turbo --ultra-f16-widths 64 128

# FP16-wide
python3 linux/build/build_network.py rdna3 --ultra \
  --profile z1-extreme-turbo --ultra-f16-widths 64 128 256
```

Each has a separate default output directory and a `precision-candidate.json`
marker. Existing model packs are reused. Shader overlays target only
`dlssnr-amd/int4-ultra/shaders/` of an existing compatible installation;
a separate rollback archive contains original shaders. No model, calibration
tensor or NVIDIA DLL is distributed. First use compiles the new shader hashes;
that one-time cost is excluded from the timings above.

Raw commands, model/shader hashes, telemetry, outputs and logs are under
`build/ultra-experiment/`. The companion JSON records the final measurements.
The review archive includes images, the report and the selected source patch;
the separate research patch preserves the rejected INT4 implementation.
