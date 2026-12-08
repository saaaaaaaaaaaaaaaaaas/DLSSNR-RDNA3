# RDNA3 Z1 Extreme: upstream 0.1.1 alpha and hotfix

Starting fork: `72c8741416c38930e70abbadfaa0db0f52ffe944`.
Upstream base: `c538883e79d0b13601f7ddd0d5e6e231bb619aa9`
(`v0.1.0-hotfix`). Targets, resolved from GitLab tags:

- `v0.1.1-alpha`: `ca359eeaa47533f7e1929a18b27b27d8efc358da`.
- `v0.1.1-alpha-hotfix`: `94190508acf079c8aa330c7bd2d778fdc0ca24b9`.

Local branch: `port/upstream-0.1.1-z1e`, isolated worktree
`DLSSNR-RDNA3-011-port`. Linux / Proton, x86_64, RDNA3 Z1 Extreme Turbo.
No RDNA4 or Windows builds, release tags, publication, or game installation.

## Feature and acceptance matrix before integration

| Area | Required behavior | Evidence |
| --- | --- | --- |
| Local branches | Include model-switch recovery (`95cd442`, `b4e1424`) and custom Small CPU INT4 (`72c8741`); exclude the unsuccessful private Silver experiment at the owner's request | Integrated; experiment tooling removed |
| Upstream alpha | Port Linux frame reuse modes, Anti-Latency, Even frame pacing, RenoDX peripheral compression and shared correctness fixes | Linux delta integrated; runtime and presentation qualification below |
| Upstream hotfix | Include Streamline/queue identity, NR Control presentation and R9G9B9E5/HDR handling fixes | Linux delta through `9419050` integrated; ASI cross-build passed |
| Peripheral compression + Ditto | Lighting uses uncompressed geometry; model guides and residual reconstruction use the same forward/inverse map; no doubled lighting or exposure | 16 Motion cases at 25/33/50/100%, lighting off/on and both orders: PASS with sync validation |
| Causal temporal NR | Preserve interval 2-4 real-frame scheduling, Fast Interleaved slot histories, motion/disocclusion/cut rejection and no extra generated-frame inference | Real Small Motion, 24 frames at interval 2: single 12 full/12 reconstructed; Fast Interleaved 3 has 15/13 including initialization/reset calls; FG x4 simulation unchanged, unexpected launches 0 |
| Reconstruction | Preserve low-resolution adaptive light/detail, stability/clamping, sharpness default 1, Lighting default off and Before NR toggle | Compression off: all 14 saved Ditto Motion outputs EXACT to pre-port; control assertions pass |
| Settings | Preserve 4.00 Network strengths, custom layer values and existing INI; new settings agree across parser, metadata, writer and UI | Real PE parser/writer and UI helpers under Wine: PASS; new reuse keys now round-trip |
| Model integrity | Preserve FP16 twin arenas, raw aliases, gfx11 WMMA rewrites, weight packing, manifests, all Small/Silver levels, custom INT4 keys and optional precision profiles | Pending |
| Numerical regression | Run required stock Small/Silver checks before/after; compare outputs to local baseline without changing known strict goldens | Pending |
| Motion qualification | Test compression off/on, identity and nonidentity edits, 25/33/50/100% scale, lighting off/on and both orders, motion/cuts and odd extents on Z1 Extreme | Pending |
| Delivery | Focused local commits, RDNA3 Turbo build and model-free package with notices and installation/rollback instructions | Pending |

Private weights, NVIDIA DLLs, game settings and generated models remain outside
Git and distributed packages. Procedural/native/Wine checks do not establish
Dragon's Dogma 2 presentation, HDR display or frame-generation compatibility.

## Reconciliation

The Linux delta was applied relative to the exact upstream base, then reconciled
with the fork's own runtime, UI, model importer and Ditto code. No Windows or
learned RDNA3/RDNA4 shader source was changed. The Silver weight-transplant
experiment was explicitly removed at the owner's request.

Peripheral compression transforms the model's color, motion and depth together.
For Ditto, a new integration shader unpacks the signed neural edit onto a uniform
grid using full-frame color/depth and the packed layout. Ditto's vendor temporal
passes then see ordinary coordinates and the original guides. Before/after NR
lighting uses full-frame geometry in both modes. Compression's edge-aware/bilinear
selector is inactive while Ditto is selected; other upsampling modes keep the
upstream mapping. Ditto recreates its stage on extent/layout changes so histories
cannot outlive their coordinate system.

The new split-only activation arena also owns an FP16 twin on RDNA3 and installs
the corresponding descriptor mapping. Tests interpose a complete run on shared
weights between two split parts and compare with an uninterrupted run. Optional
unidirectional display descriptors receive typed stand-ins when the filter is
disabled. A copied input with a distinct target returns to the caller's layout
in the first split part, so reuse can sample the anchor while later parts wait.

Before and after stock Small/Silver checks retain the existing strict-golden
FAIL: Silver 1080p is 59.0 dB from its golden; the other Silver and all Small
frames are CLOSE. Layer hashes remain identical. All 13 compared outputs match
the private pre-port snapshot byte for byte; no golden was changed. Final logs
and comparisons are under ignored `build/port-011/`.

Anti-Latency, real presentation pacing, Streamline proxy behavior, HDR display
and Dragon's Dogma 2/OptiScaler/XeSS MFG remain game-level validation items.
