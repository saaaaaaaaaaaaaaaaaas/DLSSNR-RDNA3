## Silver Ultra New Wide

Choose a shader profile in the installer or use `--silver-ultra`. Stock remains the default. These options affect Silver Ultra only.

| Option | What changes | 720p | 1080p |
| --- | --- | ---: | ---: |
| wide | Previous New Wide | 53.40 ms | 111.03 ms |
| wide-uniform | Share the wave ID in C128 and C256 | 52.29 ms | 109.76 ms |
| wide-compact | Uniform plus a smaller C512 attention shader with fewer register spills | 51.94 ms | 111.11 ms |
| wide-stripe | Compact plus a four-channel LDS layout in the C128 decoder and both C256 passes | 51.59 ms | 110.34 ms |
| Previous Budget | Comparison only, changes the image | 51.80 ms | 109.34 ms |

**Try Stripe at low resolution and Uniform or Compact at high resolution.** Stripe can be faster at low resolution and slower at high resolution. In a separate four-round comparison against Compact, Stripe reduced 720p time from 52.31 to 51.56 ms but increased 1080p time from 109.01 to 111.09 ms. The 1080p ranking varied across runs. A single 4K comparison also favored Compact (413 vs 426 ms).

The table shows median full NR inference time across three alternating rounds on Z1 Extreme, RADV PHOENIX, with unlocked clocks. Game FPS and Temporal frame times will differ. The fastest exact choices at each resolution totaled 161.35 ms versus 161.13 ms for Budget. That difference is smaller than run-to-run variation, so Budget was removed from the package. Replace the old wide-budget installer argument with one of the options above.

All three new options matched New Wide byte for byte on the tested 720p, 1080p, 1440p and 4K frames. Stripe, Compact and New Wide also matched on 24 dark motion frames at interval 3. No new model extraction is needed for an existing compatible Wide model.

## Temporal Reconstruction

Open **NR Control > Network > Temporal Reconstruction**. Three optional controls target dark backgrounds. They default to off.

- **Shadow residual** transfers a bounded lighting correction near black.
- **Noise-aware history** tolerates small color fluctuations in dark pixels.
- **Dark exposure guard** limits exposure swings caused by small input changes.

Try `profiles/balanced-dark.ini` to enable all three with Balanced. Merge its keys into the existing `[Temporal]` section. Use `profiles/balanced.ini` for comparison. Check moving silhouettes for trails and newly exposed areas for delayed lighting changes. Install the runtime and shaders together.

On the synthetic 512×288 dark motion test at interval 2, the three controls reduced mean absolute error in dark pixels by 12.1% against Balanced, using full NR as the reference. This test does not establish performance or visual quality in every game.

Linux/Proton x86-64, RDNA3 Z1 Extreme Turbo. Model weights and NVIDIA DLLs are excluded.
