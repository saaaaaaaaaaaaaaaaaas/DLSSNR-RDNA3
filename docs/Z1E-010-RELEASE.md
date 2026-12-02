# Z1 Extreme 0.1.0-z1e.3 integration

NR Control includes the OptiScaler DXGI factory/queue fix in `NR-CONTROL-OPTISCALER.md`.
The Silver Ultra installer choice applies the optional RDNA3 Turbo FP16-boundary variants from
`SILVER-ULTRA-EXPERIMENT.md`; the reported timing and PSNR differences are measurements on
that experiment, not an FPS promise. Other networks and Silver levels keep their original shaders.

On Z1 Extreme, the two resulting variant builds matched all 71 network SPIR-V files of their
respective benchmark builds byte for byte. Each passed static INT4 pipeline validation.
Stock, Conservative and Wide completed the same 24-frame 640x360 Motion fixture with model
resolution 33%, temporal interval 2, a cut, depth and simulated generated frames; Vulkan
synchronization validation was clean, each used Silver Ultra INT4 and had 12 full frames and
12 reconstructed frames. This is not a game or real FG test. Installer tests exercised all
three choices and invalid input. The NR Control DXGI regression passed under Wine, including
the negative control. The existing upstream strict golden discrepancies are unchanged.
