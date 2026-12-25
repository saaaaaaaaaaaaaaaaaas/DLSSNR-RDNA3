# RDNA3 v0.1.2-z1e.8

Local port from 86f3aa2 with selected Linux changes from upstream
94190508..561258f (v0.1.2-alpha).

- Keep the vkd3d-proton interop scope open through command recording. Handle
  failed fence reads, DXVK queue synchronization and device tracking.
- Invalidate stale history image pairs when the pool shrinks or precision changes.
  Reset Frame Reuse counters when switching modes.
- Update ReShade to 6.9.1, allow seven OptiScaler DLL names, unroll the RenoDX
  band pass and build independent shader jobs in parallel.
- Keep the RDNA3 Vulkan INT4 layer, weight tools, optimized networks, Silver Ultra
  variants and causal Temporal history. The RDNA4 FP8 WMMA path is hardware specific.

The synthetic 512×288 sequence showed lower motion-compensated luma jump error
with network history at N2 (0.4674 to 0.4171), N3 (0.6284 to 0.5667) and N4
(0.6811 to 0.6197). At N4 RGB MAE increased from 0.9818 to 1.0058.
Live game, HDR and frame generation validation remain pending.

## ViT Attention on Z1 Extreme

Silver Ultra New Wide Compact, RADV, three alternating rounds. Median GPU
milliseconds for Attention only. The two experiments used separate controls.
The host also compiled the package, so small gains need an idle retest.

| Input | Control | Group by head (8 blocks) | Control | Shifted FP16 exp |
| --- | ---: | ---: | ---: | ---: |
| 720p | 0.550 | 0.686 | 0.561 | 0.547 |
| 1080p | 2.075 | 2.275 | 2.207 | 2.162 |
| 2160p | 24.608 | 26.880 | 26.886 | 26.525 |

Both variants matched the corresponding control output byte for byte. The
four-block schedule also slowed down at 720p and 1080p. Moving the denominator
shuffle outside the accumulation changed pixels at both resolutions.

The shifted exponential saved 1–2.5% in Attention. Full network medians changed
from 53.415 to 53.146 ms, 113.328 to 115.106 ms and 486.002 to 492.580 ms.
Keep the qualified shaders in the package. Run
`python3 linux/test/check_vit_exp.py build/shift.comp` to check all 63,488
finite FP16 inputs and generate the experimental source. Compile using the
same defines as the profile's g_vitattn.spv for an isolated benchmark.
