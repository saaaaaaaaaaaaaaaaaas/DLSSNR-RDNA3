# RDNA3 Z1 Extreme: upstream 0.1.1 alpha and hotfix

Starting fork: `72c8741416c38930e70abbadfaa0db0f52ffe944`.
Upstream base: `c538883e79d0b13601f7ddd0d5e6e231bb619aa9`
(`v0.1.0-hotfix`). Targets, resolved from GitLab tags:

- `v0.1.1-alpha`: `ca359eeaa47533f7e1929a18b27b27d8efc358da`.
- `v0.1.1-alpha-hotfix`: `94190508acf079c8aa330c7bd2d778fdc0ca24b9`.

Local branch: `port/upstream-0.1.1-z1e`, isolated worktree
`DLSSNR-RDNA3-011-port`. Linux / Proton, x86_64, RDNA3 Z1 Extreme Turbo.
No RDNA4 or Windows builds, published tags/releases, or game installation.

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
| Model integrity | Preserve FP16 twin arenas, raw aliases, gfx11 WMMA rewrites, weight packing, manifests, all Small/Silver levels, custom INT4 keys and optional precision profiles | Descriptor/WMMA checks PASS; 681 learned shader binaries EXACT; all four reuse modes and private-arena interleave test PASS with sync validation |
| Numerical regression | Run required stock Small/Silver checks before/after; compare outputs to local baseline without changing known strict goldens | 13/13 output buffers EXACT; old strict-golden discrepancies unchanged |
| Motion qualification | Test compression off/on, identity and nonidentity edits, 25/33/50/100% scale, lighting off/on and both orders, motion/cuts and odd extents on Z1 Extreme | 16 compressed cases PASS; 14 uncompressed outputs EXACT; real Small and RealPhoto Ultra sequences PASS, unexpected launches 0 |
| Delivery | Focused local commits, RDNA3 Turbo build and model-free package with notices and installation/rollback instructions | Full x86_64 package built; 1863 files audited, 821 SPIR-V programs validated |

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

## Final verification and local delivery

- All four upstream reuse modes ran 12-frame static/moving/reset fixtures with
  real Small NR. Bidirectional modes made six network calls; unidirectional
  modes at period 3 made four. The private-arena split/interposed-whole tests
  are EXACT. Vulkan API/sync validation reports no errors in these runs.
- RealPhoto Small was imported with matching regular and sink INT4 packs and
  ran Ultra on Motion with compression, Ditto and causal interval 2: 12 full,
  12 reconstructed, zero unexpected launches. The final PE runtime switched
  away, recovered from a corrupt model, and returned to cached Ultra with both
  custom and stock weights. These checks do not establish trained image quality.
- The new packaged CPU decoder reproduced both official Small INT4 checksums
  (`6b682c29...`, `2467c90c...`) from stock input. All 15 importer and five INT4
  unit tests pass; the model-free portable INT4 importer has 244 allowlisted files.
- Installer backup/reinstall/uninstall, optimized Small and regular/sink Ultra
  generation tests pass in disposable directories. Generated defaults, 4.00
  controls, all metadata pointers, per-layer preservation and new reuse settings
  round trips pass. `check_paths.sh`, `check_imgui.sh` and RDNA3 host checks pass.
- All 681 compared learned shader binaries are EXACT to the previous release.
  Forty Ditto/FOV/unidirectional programs also pass standalone Vulkan 1.3
  SPIR-V validation. The package audit validates 821 programs and all three
  x86_64 runtime consumers, Turbo markers, required reconstruction shaders,
  notices, defaults and exclusion of model containers/NVIDIA DLLs.

Implementation: `65be247`; documentation and the package audit follow in local
commits. Version: `0.1.1-alpha-hotfix-z1e.1`; the matching tag remains local.

Package under `artifacts/port-011/release/`:
`DLSS-NR-AMD-Vulcan-Linux-0.1.1-alpha-hotfix-z1e.1-Z1E-Turbo-Temporal-RDNA-3.tar.gz`
(310235221 bytes). SHA-256:
`685428fb4a414be577a60d348fb1bcb7d5d99db3e8e3fb35a06923f8e58fa997`.
The adjacent checksum and `release-manifest.json` record the archive and file
hashes. It was built with `NR_GPU=rdna3 NR_ARCH=x86_64`, Turbo and two build jobs.
The unchanged pinned Vulkan loader was reused from the independently copied
dependency tree; no RDNA4 or Windows driver network was built.

The private RealPhoto outputs stay in ignored `build/port-011/realphoto-int4/`;
they are not in either distributable archive. The optional portable importer is
`artifacts/port-011/dlssnr-small-model-tool-int4.tar.gz`. Game files were not
changed, and no GitHub push or publication was performed.
