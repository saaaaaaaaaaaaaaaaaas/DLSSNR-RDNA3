# NR Control on current OptiScaler / Proton

Review base: `500aa7414f7bc2c8eba37667e6729cf2d1c5fc32` (the Small Ultra
port), following `d5a672552c2a07ae5fea8b404aeb579011f279ab` (0.1.0 hotfix port).
Reference: OptiScaler `3323e84736e1a5148c105901483e99abe0ba74fa`.

## Evidence and acceptance matrix

The owner's Dragon's Dogma 2 log loads the ASI from OptiScaler successfully and
runs NR. The game's factory returns ReShade swap-chain wrappers. After the
system Present hooks start, the menu repeatedly reports no D3D12 queue, first
on the game thread and then on the DLSS-G pacer thread (44,000 skipped frames).
The queue is recorded only for the outer wrapper. Proton's system swap chain
returns a device rather than a command queue, and the pacer thread executes no
command lists, so its thread-local fallback cannot recover the queue.

Current OptiScaler hooks its own DXGI proxy exports when installed as dxgi.dll
and calls the real DXGI underneath them. Watching only the game's dxgi.dll
therefore misses the inner factories and their swap-chain/queue association.
The prior network validation did not exercise this presentation path.

The port's `nr_pe_menu.cpp` change was a comment edit; its queue table and the
proxy-only `hook_game_dxgi` behavior were inherited. This review addresses that
compatibility gap, not a new numerical review of the Small Ultra kernels.

| Area | Planned behavior | Acceptance / evidence |
| --- | --- | --- |
| Proxy and real factories | Observe factory creation in both loaded DXGI modules before swap-chain creation | PASS: PE regression; real OptiScaler / DXVK GPU fixture |
| Nested factory creation | Observe factories even inside a wrapped CreateSwapChain call | PASS: PE fixture invokes an inner factory during a simulated outer creation call |
| Queue ownership | Record the exact queue passed to the inner factory; no arbitrary same-device queue | PASS: real D3D12 fixture with two queues / swap chains on one device; Present-only main thread |
| Duplicate exports | A shared implementation is hooked once and retains its own trampoline | PASS: PE fixture, aliased exports, both signatures, one/two-module cases, failure/null output |
| Existing rendering | Preserve game-frame adoption, Present placement, shaders, networks and settings | PASS: full RDNA3 ASI build, existing control fixture, path/ImGui checks, source diff review |
| Live target | End opens/closes NR Control before SR and with FG enabled, after resize/Alt-Tab | NOT RUN: the owner explicitly prohibited launching Dragon's Dogma 2 for tests |

No NN kernel, weights, model packing, calibration, planner, precision or shader
is changed. This is an ASI update for the existing 0.1.0 RDNA3 package.

## Validation

`linux/src/pe/nr_pe_dxgi_factories.hpp` provides separate trampolines for the
proxy and already-loaded system DXGI. It does not load another graphics module
or create a device/factory/swap chain in the game. Each observed factory uses the
existing factory-method hooks; the existing creation nesting still decides which
swap chain is adopted as the game's. Nested factories are observed even when
that nesting is nonzero. Queue storage and Present placement remain unchanged.

The standalone test uses OptiScaler `10.0.0-dev a1e0e193` (2026-11-27) copied
from the owner's installation, CachyOS Wine 11.0, DXVK and vkd3d-proton in a
disposable project-local prefix. The native D3DCompiler_47 comes from the existing
game prefix. No game executable is started and no game files/prefix are changed.

`NR_PRESENT_UNDER=1` disables the game-Present menu fallback, so it cannot mask a
broken system-Present path. All fixture command lists, including screenshot
copies, run on worker threads. The presenter never executes a list of its own.
Two swap chains use different direct queues on the same device. Both are resized
from 960x640 to 1024x720, and the actual presented buffers are read back as PPM.

- Base `500aa74`: fixture completes, but zero menu frames; both readbacks contain
  only the fixture's background; repeated missing-queue diagnostic.
- Patched source: two overlay instances, 780 drawn menu frames, zero missing-queue
  diagnostics or menu errors; both post-resize readbacks contain NR Control.
- Patched source with the owner's ReShade DLL: ReShade loads, its swap-chain
  wrappers are observed, both queues render the menu and resize successfully.
- OptiScaler `10.0.0-dev e7e3872d` (2026-10-30), before the owner's reported
  November 4 compatibility boundary: PASS, 780 menu frames, zero queue misses
  or menu errors, both queues and resize. GPU logs identify AMD Ryzen Z1 Extreme
  (RADV PHOENIX), RADV 26.2.6.
- PE hook regression passes; its outer-only negative control fails specifically
  because inner factories were not observed. The same-module case passes too.
- `control_presentation.cpp`, `check_paths.sh`, `check_imgui.sh`, and full
  `NR_GPU=rdna3 NR_JOBS=2 bash linux/build/build_asi.sh build/nr-control/asi` pass.

The fixture exercises presentation on a thread which executes no command lists;
it does not generate frames or run a neural network. Actual DD2 input, FG/MFG,
HDR, Alt-Tab, and network quality/performance are not claimed from these tests.
The neural runtime/shaders are unchanged, so numerical golden tests are outside
this presentation-only patch.

## Reproduction

After `bash fetch_deps.sh`, run the GPU-independent PE regression with Wine:

```sh
NR_WINE=/path/to/wine bash linux/test/check_dxgi_factories.sh
```

It uses a project-local prefix and writes positive, same-module and negative logs
under `build/dxgi-factories/`. To reuse a disposable prefix inside the project,
set `NR_TEST_WINEPREFIX` to its path.

Build the real presentation fixture:

```sh
x86_64-w64-mingw32-g++ -std=c++17 -O2 linux/test/nr_control_present.cpp \
  -o build/nr_control_present.exe -ldxguid -static -static-libgcc -static-libstdc++
```

Use a disposable directory containing that EXE, the chosen OptiScaler as
`dxgi.dll`, the ASI in `OptiScaler/plugins/`, and the matching probe in
`dlssnr-amd/`. Enable `[Plugins] LoadAsiPlugins=true`. Use a separate prefix with
DXVK, vkd3d-proton and native D3DCompiler_47; do not use the game prefix. From
the disposable application directory run:

```sh
WINEPREFIX=/project/local/test-prefix WINEDEBUG=-all \
WINEDLLOVERRIDES='dxgi,d3d12,d3d12core,d3dcompiler_47=n,b' \
NR_PRESENT_UNDER=1 NR_CONTROL_OPEN=1 NR_CONTROL_TRACE=1 \
NR_CONTROL_AT=12 NR_CONTROL_DUMP=menu.ppm /path/to/wine nr_control_present.exe
```

Expect `PASS: two queues, Present-only thread, resize`, nonuniform
`surface-0.ppm` and `surface-1.ppm`, menu trace lines, and no `has no D3D12 queue`
diagnostic. `menu.ppm` is the ASI's own readback before the fixture's resize.
Existing models/shaders are not needed for this menu-only check.

## Delivery

The update replaces only `OptiScaler/plugins/dlssnr-amd.asi` with the game closed.
Back up the old ASI outside the plugins directory first. Restore that file to
roll back. Keep the installed 0.1.0 RDNA3 models, shaders, probe and settings.
No OptiScaler/provider replacement is needed. Artifact paths and final source ID
are listed below.

- Branch: `fix/nr-control-optiscaler-dxgi`.
- ASI source/build ID: `ff5934c`. The main ASI object was recompiled after the
  commit to stamp that ID and relinked with the full build's unchanged objects.
  Subsequent documentation commits do not change the executable.
- Final ASI was tested again with November 27 OptiScaler and ReShade: PASS,
  782 menu frames, two overlays, zero missing-queue/menu errors. Both captured
  1024x720 buffers contain the menu; baseline captures are uniform backgrounds.
- Final ASI SHA-256:
  `f6fef9cbdf6890af5f2942e322cc0b11ac0f5a574899de02da59f290cec03800`.
- Archive: `artifacts/nr-control-hotfix/NR-Control-OptiScaler-ff5934c-rdna3.tar.gz`.
  SHA-256: `27238b36bd38e5c1fd5980ce31af5461e9b1c3a7e3f5a8776276810d25d0b8cc`.
  Its eight files are the ASI, README, project license and five dependency notices.
  The archive was audited against that exact allowlist; it contains no models,
  NVIDIA files, OptiScaler or ReShade binaries.
- Screenshots: `artifacts/nr-control-hotfix/screenshots/before.png`, `after.png`
  and `menu.png`. These are standalone test readbacks, not game screenshots.
- Evidence: `artifacts/nr-control-hotfix/evidence/` contains successful baseline,
  final, older-OptiScaler and PE regression logs. Build logs are
  `build/nr-control-build.log`, `build/nr-control-build-final.log`,
  `build/nr-control-build-stamped.log`.
- The rebuilt probe is byte-identical to the installed probe:
  SHA-256 `bab4af7272debf996d6de6dca36f46c3d0975e39a96f673d5aae8df18cacab93`.
  It is deliberately absent from the update.
- Final PE: AMD64, zero timestamp, exports InitializeASI, no static Vulkan-loader
  or dynamic MinGW/libwinpthread imports. No release tag is created.
