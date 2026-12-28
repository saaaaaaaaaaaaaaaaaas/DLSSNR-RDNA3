#!/usr/bin/env bash
# Targeted RDNA3 reconstruction checks, without building a network or a package.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
out=build/temporal-pair
mkdir -p "$out/runtime"
glslang=${NR_GLSLANG:-toolchain/glslang/bin/glslang}
"$glslang" -V --target-env vulkan1.3 linux/shaders/passes/runtime_seamless.comp -o "$out/runtime/runtime_seamless.spv"
"$glslang" -V --target-env vulkan1.3 -DNR_TEMPORAL_PAIR=1 linux/shaders/passes/runtime_seamless.comp -o "$out/runtime/runtime_seamless_pair.spv"
"$glslang" -V --target-env vulkan1.3 -DNR_TEMPORAL_PAIR=1 -DNR_FUSED_HISTORY=1 linux/shaders/passes/runtime_seamless.comp -o "$out/runtime/runtime_seamless_fused.spv"
"$glslang" -V --target-env vulkan1.3 linux/shaders/passes/runtime_flow_lite.comp -o "$out/runtime/runtime_flow_lite.spv"
"$glslang" -V --target-env vulkan1.3 linux/shaders/passes/motion_estimate.comp -o "$out/runtime/motion_estimate.spv"
for shader in "$out/runtime/"*.spv; do spirv-val --target-env vulkan1.3 "$shader"; done
for fixture in temporal_pair residual_stability temporal_quality; do
    g++ -std=c++17 -O1 -DNR_ARCH_RDNA3=1 -Itoolchain/Vulkan-Headers/include \
        -Ilinux/src/core -Ilinux/src/pe "linux/test/$fixture.cpp" -lvulkan -o "$out/$fixture"
done
"$out/temporal_pair" "$out/runtime"
"$out/temporal_quality" "$out/runtime"
for histories in 1 2; do
    TEMPORAL_TEST_HISTORIES=$histories "$out/residual_stability" "$out/runtime" "$out/stability-$histories"
done
TEMPORAL_TEST_HISTORIES=2 TEMPORAL_TEST_FLOW=1 "$out/residual_stability" "$out/runtime" "$out/stability-flow"
TEMPORAL_TEST_SHADOWS=1 TEMPORAL_TEST_HISTORIES=2 TEMPORAL_TEST_FLOW=1 "$out/residual_stability" "$out/runtime" "$out/stability-shadows"
TEMPORAL_TEST_QUALITY=1 TEMPORAL_TEST_HISTORIES=2 TEMPORAL_TEST_FLOW=1 "$out/residual_stability" "$out/runtime" "$out/stability-quality"
