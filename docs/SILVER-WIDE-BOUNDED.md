# Silver Ultra Wide: speed within a 3 dB quality budget

Baseline: current Wide from `6511a1a`. Research infrastructure starts from
`f7354ab`; the previous Maximum experiment is not the quality reference.
Target: Linux RDNA3, Z1 Extreme, Turbo. Release target: `main`, `v0.1.1-z1e.5`.

The owner's quality budget means candidate PSNR to a common independent NVIDIA
reference may be at most 3 dB below Wide's score to that same reference. PSNR
between a candidate and Wide measures agreement, not this quality loss.
Prefer exact outputs and reject candidates without repeatable GPU time savings.

| Area | Acceptance |
| --- | --- |
| Exact speed changes | Full Wide float outputs match; no learned operation or precision change |
| Approximation | Same-input NVIDIA-reference PSNR loss <=3 dB at each supported reference extent |
| Generalization | Second natural image, procedural motion, finite/deterministic output and alpha |
| Timing | Complete neural pass, warmup, alternating repeated runs, GPU clocks recorded |
| Integration | Scope to Silver Ultra Wide; other models and existing temporal/Relight controls preserved |
| Delivery | Model-free local update and rollback; no automatic game changes or publishing |

Before research, cached 1080p Wide scores 41.0312 dB against the repository's
matching NVIDIA capture. Previous Maximum scores 26.8737 dB and fails the budget
by a large margin; it is not an accepted candidate for this request.

Initial exact hypothesis: persistent queue launch counts were tuned around a
64-CU GPU. Z1 Extreme has a much smaller execution footprint. Benchmark its
existing per-width queue-count overrides before changing kernels or precision.

Second exact hypothesis: stream each expanded hidden group directly into its
middle accumulators. RDNA3 stores every operand as FP16, so retaining eight
hidden fragments per token wave puts much more pressure on registers than the
original FP8 layout. Retain all fragments, quantizers and increasing hidden-k
reduction order; only their lifetimes change.

## Selected implementations

**Exact** streams expansion into the middle accumulators a hidden group at a
time, instead of retaining the whole expanded operand array. Every valid-token
matrix product, conversion, saturation and hidden-k accumulation order is
retained. The INT4 pair rewrite, FP16 twins, raw alias bindings, physical weight
strides and inference plan are unchanged. The shader selects the existing group
of four for C64/C128 and group of one for INT4 C256. Default generic and original
Wide builds remain byte-identical when the new option is omitted.

**Budget** adds a deliberate approximation only to `fswinpup64`, the persistent
C64 decoder: keep two of eight hidden fragments per head, using groups of two.
Attention, residuals, the other widths, the encoder and ViT stay complete. It
changes exactly one module relative to Exact, plus its marker. Existing weights
and their physical strides are reused; no calibration or model replacement is
needed. A build-time guard rejects streaming widths that do not tile the group.

The regular installer choice `wide` uses Exact. `wide-budget` is an additional
explicit choice. Exact is the preferred starting point when preserving the
picture matters; Budget spends some quality for a modest additional saving.
Previous `maximum` remains a separate older experiment outside this request's
quality budget.

## Repeated GPU measurements

AMD Ryzen Z1 Extreme / RADV PHOENIX; pinned glslang 16.5.0. Three alternating
processes per case, eight warmups and 20 timed complete neural passes per process.
For 640x360, 80 warmups/80 timed passes stabilize the clock after CPU setup.
Clocks and power were not forced; actual GPU clocks/cycles are in the JSON.
Compilation, weight upload and the rest of the game are outside these timings.

| NR processing extent | Original Wide | Exact | Exact time saved | Budget | Budget time saved |
| --- | ---: | ---: | ---: | ---: | ---: |
| 640x360 | 15.420 ms | 14.239 ms | 7.66% | 13.937 ms | 9.62% |
| 1280x720 | 56.194 ms | 51.394 ms | 8.54% | 51.096 ms | 9.07% |
| 1920x1080 | 120.844 ms | 110.312 ms | 8.72% | 107.911 ms | 10.70% |

The second natural scene (Witcher3, 1080p, two alternating rounds) measures
120.307 / 108.993 / 107.486 ms respectively. All repeated outputs are finite and
deterministic. The initial short-warmup 640x360 screen had clock transients;
its raw results are retained privately, while the table uses the longer warmup.
These are neural-pass savings, not measured game FPS gains.

Single-run validation also covers native 1440p and 4K reference inputs and odd
641x359 input. Those timings are recorded but are not repeated performance claims.
Exact's full RGBA32F output matches Wide on every frame in all seven image/extent
cases, including the second scene and odd extents.

## Quality budget

Same native inputs, same independent NVIDIA reference, RGB8 PSNR with peak 255:

| Extent | Wide and Exact | Budget | Budget loss |
| --- | ---: | ---: | ---: |
| 1920x1080 | 41.0312 dB | 39.4007 dB | 1.6306 dB |
| 2560x1440 | 40.5682 dB | 39.4755 dB | 1.0928 dB |
| 3840x2160 | 40.8120 dB | 39.7906 dB | 1.0214 dB |

`linux/test/score_silver_wide.py` verifies the matching inputs, deterministic
outputs, Exact equality and the <=3 dB budget. It does not confuse agreement
with Wide with quality loss to the independent reference. This bound is measured
on these single-pass standard-control captures. It is not a universal guarantee
for other games, HDR, elevated intensity or multiple passes.

## Verification and rejected candidates

- Both canonical builds validate all 79 Vulkan 1.3 SPIR-V modules, including
  inherited temporal variants. The canonical Exact main modules match the
  measured research candidate byte for byte.
- 144 procedural Motion frames: Wide/Exact/Budget, full NR and N=2. The actual
  Silver optimized model and Ultra INT4 layers are asserted. Cuts, invalid motion,
  depth and FG x4 callbacks are included. All six runs pass Vulkan synchronization
  validation. Exact matches Wide on all 48 Motion output frames. Budget keeps
  alpha exact; its worst RGB8 agreement to Wide is 46.96 dB at N=1 and 50.28 dB
  at N=2. These are agreement scores, not NVIDIA-reference quality-loss scores.
- Fresh generic and original Wide SPIR-V/control markers are byte-identical.
  The required default-network suite was rerun: quantizer/decoder, both exhaustive
  2^32-input rounding checks and WMMA lane checks pass. All seven actual raw
  control images and per-layer hashes match the pre-change captures. The stored
  1080p golden mismatch (59.0 dB) was already present; the overall suite returns
  FAIL before/after, with 1440p/4K CLOSE. No golden was replaced.
- Installer tests cover both module sets and their marker, original model/data
  preservation, plugin coexistence, reinstall and interrupted uninstall. Invalid
  network/profile/pruning combinations reject before deleting an output folder.
- Queue workgroup-count overrides had no repeatable win. Streaming groups of
  one/two were slower than four on the plain widths. C32 streaming gave no
  additional saving. Removing half the MLP at entire C64/C128/C256 levels lost
  approximately 7.87/8.84/11.66 dB and was rejected. Decoder-only half-width at
  C128/C256 also exceeded the budget. C64 decoder half/quarter/eighth candidates
  were compared; quarter with streamed groups of two was selected for Budget.
- Missing INT4 cache parents made the old benchmark silently recompile captured
  pipelines. The benchmark now creates its configured private cache directory.
  A cached control remains byte-identical; this only removes repeated setup work
  outside the timed GPU passes.

Windows/RDNA4, RenoDX/Relight, runtime controls and weight packing are unchanged.
No game files were modified and no game was launched. The model-free
`v0.1.1-z1e.5` release also includes two-history temporal reconstruction and
optional Optical Flow Lite. Independent game visual qualification remains pending.

## Build and local delivery

```sh
python3 linux/build/build_network.py rdna3 --ultra \
  --profile z1-extreme-turbo --ultra-f16-widths 64 128 256 \
  --ultra-wide-speed exact --out build/silver-wide-exact

python3 linux/build/build_network.py rdna3 --ultra \
  --profile z1-extreme-turbo --ultra-f16-widths 64 128 256 \
  --ultra-wide-speed budget --out build/silver-wide-budget
```

Omitting `--ultra-wide-speed` builds original Wide without streaming. Default output folders for
the two new modes are distinct. `wide-speed.json` records the selected mode,
complete/pruned scope and unchanged weight layout.

The full model-free release and checksum are under `artifacts/z1e5/release/`.
The installer offers the optimized exact Wide and optional Budget; unattended
installs use `--silver-ultra wide` or `--silver-ultra wide-budget`. Existing model
files are reused. The release also includes the new temporal reconstruction.

Raw commands, immutable shader candidates, logs and private model inputs remain
under `build/silver-bounded/`. Numeric evidence is in
[SILVER-WIDE-BOUNDED.json](SILVER-WIDE-BOUNDED.json). To recheck the independent
quality budget against the saved outputs:

```sh
python3 linux/test/score_silver_wide.py --root build/silver-bounded \
  --out build/silver-bounded/nvidia-quality.json
```
