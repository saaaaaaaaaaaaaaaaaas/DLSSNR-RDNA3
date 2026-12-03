# Recoverable network builds on RDNA3

Source: `3ba680d599305ac88c9fa07730771511d09be058`, branch
`fix/nr-control-model-switch`. Scope: Linux RDNA3 Z1 Extreme Turbo runtime and
NR Control. No network arithmetic, shader changes, RDNA4 builds or new weights.

The reported game run used a custom imported Small optimized hybrid with stock
INT4 files at Ultra Performance. The INT4 source-key check correctly rejected
`b11`, but the background build failure permanently disabled the entire session.
The error also incorrectly named the Silver INT4 file. An explicit Layer1 model
independently overrode the global Network page selection.

| Feature | Acceptance | Evidence |
| --- | --- | --- |
| Custom Small Ultra | Reject mismatched INT4 weights; fall back to the custom FP8 Performance network | RealPhoto private hybrid + stock INT4: PASS at 376x212 |
| Matching INT4 | Compatible weights still run Ultra without fallback | Stock Small Ultra and return to its cached runtime: PASS |
| Build failure isolation | A bad model cannot disable switching to another model or an already built model | Corrupt legacy pack after initial availability check; switch and return: PASS |
| Exhausted choices | Stop rebuilding unavailable choices; keep polling settings | All ten choices rejected by fault injection; 100 further calls without rebuild: PASS |
| GPU failure | Device loss remains fatal; never retry it as an ordinary model failure | Injected `VK_ERROR_DEVICE_LOST` in background build: PASS |
| Memory failures | Preserve bounded delayed host-memory retries | Injected first host OOM; delayed retry succeeds: PASS |
| Network page | A single NR selection follows the model selected here; preserve multilayer overrides | Actual UI helpers, INI save/read, out-of-order layer sections and custom intensity: PASS under Wine |
| Diagnostics | Report the actual INT4 filename and rejection reason | Small mismatch names Small INT4 pack and `b11`; UI retains this reason: PASS |
| Compatibility | Build RDNA3 plugin; preserve shader bytes and custom settings/weights | Plugin build, path and ImGui checks: PASS; numerical checks below |
| Distribution | Local model-free hotfix with notices and exact source ID | ASI built from `95cd442`; archive audit below |

Private game logs, settings and weights are test inputs under ignored `build/`;
they are never committed or redistributed. Runtime qualification is separate
from in-game visual validation.

The importer and new custom INT4 generation are a separate workstream. This fix
does not alter their format, source-key validation, installed filenames or
precision selection. Fallback applies only when the requested build fails.
Replacing weights during a game session still requires restarting the game to
clear a model's recorded unavailability and cached weights.

## Regression fixture

```sh
bash fetch_deps.sh
NR_GPU=rdna3 NR_SHADER_PROFILE=z1-extreme-turbo NR_JOBS=2 \
    bash linux/build/build_asi.sh artifacts/model-switch/asi
bash linux/test/build_network_switch_recovery.sh
WINEPREFIX="$PWD/build/model-switch/wine-prefix" WINEDEBUG=-all \
    wine build/model-switch/network_switch_recovery.exe --config-only
```

The GPU fixture takes a **disposable private copy** of an installed model tree
and its INI. It deliberately corrupts and restores its legacy model to exercise
a real build error; never point it at the game installation. Pass the Windows
path to that copy (`Z:/.../installed`). Default mode expects a custom optimized
hybrid paired with incompatible stock INT4 packs. `--matching-int4` instead
expects matching packs and verifies Ultra. `--exhausted` and `--device-lost`
inject their own faults. `NR_TEST_FAULT=net_oom:@1` exercises delayed retry.

The GPU cases pass on Z1 Extreme / RADV PHOENIX with Vulkan validation and sync
validation. Logs are in ignored `build/model-switch/`. Dragon's Dogma 2 and the
other workstream's newly generated custom INT4 packs have not been tested here.
The Wine device-creation path reports `01387`: its injected
`VK_EXT_external_memory_dma_buf` dependency lacks `VK_KHR_external_memory_fd`.
This occurs before the first network build. The final fixture passes the input
in GENERAL layout and uses in-place output; there are no subsequent command
layout or sync validation errors. This is not a clean validation run.

Both required `check_rdna3.py` and `check_rdna3_small.py` were run with stock
packs. Their strict golden verdict remains FAIL, as recorded before this fix:
Silver 1080p differs at 59.0 dB, other Silver and all Small frames are CLOSE;
both models' activation hashes are identical to their existing goldens. All
12 repeated frame outputs plus the engine-path output match the pre-fix
Small-Ultra worktree byte for byte. No golden was changed. Comparison hashes
are saved in `build/model-switch/baseline-frames.json`.

## Local hotfix

`artifacts/model-switch/NR-Control-Model-Switch-95cd442-RDNA3.tar.gz` contains
the ASI under `OptiScaler/plugins/`, a short installation/rollback guide and
dependency notices. Close the game, back up its existing ASI outside the plugins
folder, then replace that ASI. Settings, shaders, model packs and generated
custom INT4 files are separate from this hotfix. Restart the game after changing
weights. The new plugin identifies its build as `95cd442`.

The archive's allowlist contains only that plugin, README and license notices;
no weights or NVIDIA DLLs. Nothing was installed into the game or published.
The processing shaders rebuilt by the ASI builder are compared separately in
`build/model-switch/shader-comparison.json`; network shaders were not changed.
