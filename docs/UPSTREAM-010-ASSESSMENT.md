# Candidate upstream port assessment

The previous local worktree lost its Git administration directory. Its 1,398
tracked files matched the published `v0.0.9-z1e.3` commit `1509b06` byte for
byte, including symlinks; the source files were left untouched. This isolated
clone starts from the same commit and has independently fetched dependencies.

Upstream advertises `v0.1.0` (`a0b75c37f9cb78d59fee830301607f1a5f72c875`)
and `v0.1.0-hotfix` (`c538883e79d0b13601f7ddd0d5e6e231bb619aa9`), and no
`v0.0.10` tags. The port assumes that the request refers to these versions,
the only newer upstream release and hotfix in the named repository.

| Area | Evidence and acceptance target if confirmed |
| --- | --- |
| Scope | Examine upstream delta from `9503f6b180df45305b38fbd21cd9f705164f2ab1`; preserve Windows and RDNA4 build exclusions and the existing Z1 Turbo path. |
| Learned models | Maintain FP16 twin arenas, weight packing, kernel/manifest agreement and numerical reference. New optimized small-model levels need explicit RDNA3 support and measured validation, not a simple RDNA4 rename. |
| Frame scheduling | Preserve our causal temporal reconstruction and Fast Interleaved cadence, per-slot motion, disocclusion/cut handling and no extra NR on generated frames. Upstream frame reuse has different latency and host/FG lifetime requirements; establish an explicit compatibility policy and test it. |
| Neural edit | Preserve Ditto 0.5.4, guided adaptive light/detail edits, sharpness default 1 and Lighting default off, including alpha, SDR/HDR and existing configuration. |
| Hotfix | Verify motion-vector offsets/barriers, input/output size handling, FG input lifetime, installer backup/retry and OpenRR coexistence where applicable. |
| Release | CPU and target GPU tests, original/small-model checks where affected, Motion scene with lighting off, Vulkan validation, all installer configurations and package audit. No claim of game, HDR presentation or FG compatibility without those tests. |

A three-way merge preview using upstream 0.0.9 as the explicit base exposes
many overlaps in build scripts, runtime, PE/OptiScaler and UI code as well as
Windows rename/delete conflicts. The integration needs focused Linux/RDNA3
reconciliation; an unreviewed merge or wholesale replacement is unsafe.

## Baseline on 2026-12-01

- Source `1509b06c79ceeda15061ce287a45ca072475d5f8`; the recovered checkout's
  1,398 tracked files match the old worktree byte for byte. Its untracked source
  files are release archives, retained in the old worktree.
- `bash fetch_deps.sh` and `bash linux/test/check_rdna3_port.sh` passed in this
  isolated checkout. GPU: AMD Ryzen Z1 Extreme, RADV Mesa 26.2.6-arch3.1.
- Before any port changes, `check_rdna3_small.py` with the locally owned small
  model reports **FAIL** against the existing strict golden: outputs are CLOSE
  at 66.4 dB (1080p), 65.3 dB (1440p) and 70.7 dB (4K); layer hashes are
  identical. Do not replace or update the golden to hide this pre-existing
  baseline discrepancy; compare a post-port run to this baseline as well.
- Before port changes, `check_rdna3.py` also reports **FAIL** against its old
  strict golden: 59.0 dB at 1080p (below its 60 dB close threshold), 60.6 dB
  at 1440p and 65.8 dB at 4K. Its layer hashes and both exhaustive E4M3
  quantizer tests are identical. The engine FP16 path passed. Preserve the
  original goldens and use direct before/after comparisons as well.
- Baseline `ditto_relight_motion.cpp` passed on the Z1 Extreme with Vulkan
  synchronization validation at 25%, 33% and 50% model scale, Lighting on and
  off, and separate controls, cut, static and moving scenes. Local logs and
  image outputs are under `build/port-010/baseline-motion*`.

## Port checks

These checks describe the initial 0.1.0 port. The subsequent Small Ultra INT4
work and its own qualification are recorded in `RDNA3-SMALL-ULTRA-PORT.md`.

- The post-port full and small model frame outputs at 1080p, 1440p and 4K match
  this machine's pre-port outputs byte for byte; both original strict golden
  checks still report the same pre-existing FAIL. Layer hashes remain exact.
- Baseline and post-port procedural Motion output buffers matched byte for
  byte in all 42 saved buffers with synchronization validation.
- Frame reuse with moving guides and a real Small or optimized Small
  Performance network ran 12 frames and six split network evaluations per
  run, including a reset, with Vulkan synchronization validation clean. This
  standalone fixture is not a game presentation or FG compatibility test.
- Actual 640x360 Motion with temporal interval 2 and Lighting off: regular and
  Fast Interleaved small-model outputs matched the prior package byte for byte;
  the legacy experimental model also matched its prior output in all 24 frames.
- The original custom small-model importer has passed its 10 local unit tests.
- Local disposable installer tests passed for OptiScaler plugin coexistence,
  original-file backup, reinstall, interrupted uninstall, legacy and optimized
  Small weights, and a package with no Small Ultra shaders.
- Upstream delayed frame reuse passed validation for static and moving guides,
  a cut, two-frame presentation delay, and a real Small NR model: 12 inputs,
  six network evaluations, 426 network dispatches. This is a Vulkan fixture,
  not a game or frame-generation qualification.
- Silver INT4 weights generated from the locally owned model matched upstream's
  SHA-256; Silver shaders retain the previous RDNA3 overlays.
- CC_SMALL_FP8_OPTIMIZED Quality and RDNA3-adapted Performance ran the real
  model on a 24-frame Motion fixture. Performance deliberately uses full ViT
  attention, not upstream's 4K key/value pooling or ViT-tail shortcut; Ultra
  remains disabled pending an RDNA3 ViT int4 port. This is not feature parity
  for those optimizations, nor a claim of game or FPS qualification.
