# Temporal NR is finally usable in motion

We fixed a bug in Temporal reconstruction. After a skipped inference the next full NR pass ignored its previous network output even when NRPreHistory and NRPostHistory were enabled. The change between reconstructed and full frames could cause severe flicker in shadows, exposure and fine detail.

The fix carries motion across skipped frames, validates the path against color and available depth, and reprojects the last full NR output for both network blocks. The original Pre and Post controls still apply. Cuts and invalid paths reject history. In Dragon’s Dogma 2 the tester reported that the visible flicker disappeared even at interval 3 with XeMFG x4. Other games and scenes can differ.

## Settings and acceptance checks

Open NR Control with End and go to Network > Seamless temporal NR. Install the runtime and matching shaders together. Keep your own models. Merge a profile into the existing [Temporal] section if desired.

| Setting | Default | Behavior to check |
|---|---|---|
| NetworkHistory | On | Restore Pre and Post history across intervals 2–4. |
| NetworkHistoryFast | On | Reuse guide buffers with two previous histories. |
| FusedHistory | On | Combine projection with reconstruction when Fast is available. FP32 uses separate projection on full frames. |
| BlendHistories and MultiScale | Balanced only | Mix compatible histories and reconstruct detail at several scales. MultiScale uses more memory. |
| MotionRefinement | Off | Test separately on moving silhouettes using balanced-motion.ini. |
| NativeHistoryFilter | Off | Sample the full NR history with five-tap Catmull-Rom. Check fine edges. |
| NativeMotionSampling | Off | Use nearest sampling when resizing motion vectors. |
| ForceDepthCapture | Off | Request available game depth at D3D12 Present. Copies and synchronization may cost performance and memory. |
| NativeDepthSelection | Off | Choose motion from the nearest of five depth samples for shared network history. Requires depth. |

Nine earlier experimental controls were retired. Old values for those controls are ignored. Baseline keeps the history fix enabled. For an old experimental INI check that all three history switches are on. Frame Reuse remains a separate, incompatible mode.
