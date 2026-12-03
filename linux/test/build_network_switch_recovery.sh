#!/usr/bin/env bash
# Build after NR_GPU=rdna3 NR_SHADER_PROFILE=z1-extreme-turbo build_asi.sh <objects>.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
objects=${1:-artifacts/model-switch/asi}
out=${2:-build/model-switch}
mkdir -p "$out"
cxx=${NR_MINGW:-x86_64-w64-mingw32-g++}
"$cxx" -std=c++17 -O2 -DNR_ARCH_RDNA3=1 -DNR_INT4=1 \
    -Itoolchain/Vulkan-Headers/include -Itoolchain/imgui-nr -Ilinux/src \
    -Ilinux/src/core -Ilinux/src/pe -Ilinux/src/ui \
    -c linux/test/network_switch_recovery.cpp -o "$out/network_switch_recovery.o"
units=(session config interop vram_ledger log vkdevice nr_runtime nr_native_plan nr_renodx
       nr_frame_reuse nr_wilsjo2 renodx_route control screenshot vulkan_lazy_s vulkan_lazy_c)
objs=()
for unit in "${units[@]}"; do objs+=("$objects/$unit.o"); done
"$cxx" -Wl,--no-insert-timestamp -o "$out/network_switch_recovery.exe" \
    "$out/network_switch_recovery.o" "${objs[@]}" "$objects"/mh_*.o \
    -ld3d12 -ldxgi -lole32 -lversion -static -static-libgcc -static-libstdc++
