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
| Local branches | Include model-switch recovery (`95cd442`, `b4e1424`), custom Small CPU INT4 (`72c8741`), and private Silver experiment tooling (`d9e046c`) | Pending |
| Upstream alpha | Port Linux frame reuse modes, Anti-Latency, Even frame pacing, RenoDX peripheral compression and shared correctness fixes | Pending |
| Upstream hotfix | Include Streamline/queue identity, NR Control presentation and R9G9B9E5/HDR handling fixes | Pending |
| Peripheral compression + Ditto | Lighting uses uncompressed geometry; model guides and residual reconstruction use the same forward/inverse map; no doubled lighting or exposure | Pending |
| Causal temporal NR | Preserve interval 2-4 real-frame scheduling, Fast Interleaved slot histories, motion/disocclusion/cut rejection and no extra generated-frame inference | Pending |
| Reconstruction | Preserve low-resolution adaptive light/detail, stability/clamping, sharpness default 1, Lighting default off and Before NR toggle | Pending |
| Settings | Preserve 4.00 Network strengths, custom layer values and existing INI; new settings agree across parser, metadata, writer and UI | Pending |
| Model integrity | Preserve FP16 twin arenas, raw aliases, gfx11 WMMA rewrites, weight packing, manifests, all Small/Silver levels, custom INT4 keys and optional precision profiles | Pending |
| Numerical regression | Run required stock Small/Silver checks before/after; compare outputs to local baseline without changing known strict goldens | Pending |
| Motion qualification | Test compression off/on, identity and nonidentity edits, 25/33/50/100% scale, lighting off/on and both orders, motion/cuts and odd extents on Z1 Extreme | Pending |
| Delivery | Focused local commits, RDNA3 Turbo build and model-free package with notices and installation/rollback instructions | Pending |

Private weights, NVIDIA DLLs, game settings and generated models remain outside
Git and distributed packages. Procedural/native/Wine checks do not establish
Dragon's Dogma 2 presentation, HDR display or frame-generation compatibility.
