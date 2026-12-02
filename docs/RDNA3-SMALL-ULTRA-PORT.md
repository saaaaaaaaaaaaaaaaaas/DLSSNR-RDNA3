# RDNA3 Small Ultra INT4 port

Scope: port upstream `v0.1.0-hotfix` (`c538883e79d0b13601f7ddd0d5e6e231bb619aa9`) Small Ultra Performance to the Z1 Extreme Turbo branch at `d5a6725`. This intentionally quantizes ViT layers and therefore requires a separate reference from both Small Performance and the unmodified models. NVIDIA models and derived weights remain outside Git and distributable packages.

| Area | Acceptance |
| --- | --- |
| RDNA3 ViT INT4 | gfx11 INT4 pipelines, paired WMMA rewrite, raw aliases, side-copy packing and installed weights agree; no RDNA4 compilation. |
| Raster padding | Preserve full attention on RDNA3; select upstream regular/sink calibration at the correct rasters and fall back for unsupported column-only rasters. |
| Runtime and installation | Select Ultra only when shaders, correct generated weights and pipeline-binary support exist; preserve Performance fallback and all existing networks. |
| Numerical evidence | Verify both generated Small INT4 packs against upstream checksums; exercise real GPU results, repeated outputs, cut/motion and temporal reconstruction. Compare to a separate reference, never overwrite existing goldens. |
| Regression | Check existing small, full and legacy Silver INT4 models before and after; compare outputs and report any baseline failures independently. |
| Integration | Validate all INT4 shader rewrites and packaged shaders, installer and model-free package. Game/HDR/FG claims require separate real-game checks. |

## Status

- RDNA3 overlay reuses the existing gfx11 ViT INT4 kernels with Small-specific upstream tables; it retains full ViT attention and does not implement upstream KV pooling or tail compaction. A separate marker selects edge-sink classification without enabling tail compaction.
- The regular and sink model packs generated from the locally owned model matched upstream SHA-256 (`6b682c29…` and `2467c90c…`). The installer test generates and verifies both packs in a disposable game directory.
- On Z1 Extreme, all seven INT4 pipelines passed creation and WMMA rewrite with Vulkan validation. The 24-frame 640x360 procedural Motion fixture at 33% model scale passed with Temporal interval 2 and with Fast Interleaved (three slots), including cut and generated-frame simulation; a second Ultra run matched byte for byte. This is not a game or real frame-generation test.
- Baseline Small, Silver and legacy Silver INT4 tests had the same known strict-golden discrepancies on this host, with identical layer hashes. The legacy INT4 test harness needed its generator invocation updated for the upstream CLI; its generated weights match the existing checksum. The 18 saved frame outputs at 1080p, 1440p and 4K match before/after byte for byte for all three models. The full and Small original golden checks and legacy INT4 check still report their original strict-golden failures; their layer hashes match.

- Ultra was exercised with the real model at 1080p, 1440p and 4K. At 1440p it selected the sink pack; at 2240x1260 it correctly disabled INT4 and matched RDNA3 Performance byte for byte. At 1440p, removing only the sink weights also falls back to the same Performance output; with the sink weights restored the original Ultra output is unchanged.
- Upstream Frame Reuse with Ultra INT4 passed a 12-frame fixture including a reset and split network recordings, with Vulkan synchronization validation.
- No independent approved Small Ultra output reference or real-game HDR/FG capture is available. The INT4 network changes the picture; repeatability and the checks above do not prove perceptual or game compatibility.
