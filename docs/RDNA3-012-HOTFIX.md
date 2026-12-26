# Local RDNA3 Linux hotfix

Base 4c9f3a1 with fixed-cadence Temporal stabilization.
Upstream 561258f55ab1e220933597a01c2b7dd179d35269 to
abefa733b86ade1a494f1a1d333a01c81adf4720 (v0.1.2-alpha-hotfix).

| Scope | Acceptance |
| --- | --- |
| Linux PE menu, control, HUD capture and device lifetime | Port eight Linux files and cross-compile |
| Temporal Reconstruction after upscale | Check mixed render/output sizes, N2/N3 cadence and recovery |
| Local RDNA3 | Preserve INT4, fixed cadence and Temporal history, exclude experimental reconstruction |
| Integration | Live Proton/OptiScaler placement switches require game validation |

## Placement handoff

The D3D12 hook releases the ASI mutex while the external upscaler runs.
Revalidate the published chain version and evaluation counter before writing
the output. When entering After with Temporal active, use a nonblocking
re-entry if guide finalization has not already taken the mutex. On contention,
leave the upscaled image intact and retry on the next evaluation. Request a
history reset on entry or after a gap. The steady-state interval is unchanged.
This is a mitigation. No game hang stack was available and the guide
finalization and initial lock paths still use blocking synchronization.

## Local checks

- Cross-built the RDNA3 ASI with NR_INT4=1 and z1-extreme-turbo.
- Validated all three runtime_seamless shaders with spirv-val for Vulkan 1.3.
  The binaries match the ones used by the sequence fixture.
- On Z1 Extreme, ran the Silver Ultra sequence with RUN_SEQUENCE_STAGE_SINGLE=1,
  RUN_SEQUENCE_AFTER_START=2, RUN_SEQUENCE_FAST_SHADERS pointing to the
  RenoDX shaders, and RUN_SEQUENCE_DEPTH pointing to half-size float guides.
  Supply 512x288 RGBA8 input and 256x144 motion (two UV floats) and depth
  (one float). Two full warmup frames precede 12 Temporal frames.
  Full/reconstructed counts were 6/6, 4/8 and 3/9 at N2, N3 and N4.
  Each sequence produced 14 distinct outputs. This exercises Temporal
  activation after SR on Vulkan, without the D3D12 hook or an actual MFG chain.
- Wine config roundtrip passed 98,304 combinations plus invalid values.
- Local archive reuses the 0.1.2 z1e.8 package tree, updates the ASI,
  probe, Temporal notes and three shaders in all 15 runtime directories.
  No live installation, publishing or model extraction.
- check_temporal_pair.sh completed on RADV PHOENIX, including all five stability runs.
