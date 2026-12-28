#!/usr/bin/env bash
# Compile the optional Turbo profiles, verify their scope and validate SPIR-V.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
root=build/ultra-speed
build_profile() {
    local name=$1
    shift
    python3 linux/build/build_network.py rdna3 --profile z1-extreme-turbo --out "$root/$name" "$@"
}
small=(--network CC_SMALL_FP8_OPTIMIZED-ultra)
silver=(--ultra --ultra-f16-widths 64 128 256 --ultra-wide-speed)
build_profile small "${small[@]}"
for variant in stream wide; do
    build_profile "$variant" "${small[@]}" --small-ultra-speed "$variant"
done
for divisor in 4 8; do
    build_profile "div$divisor" --ultra --ultra-mlp-divisor "$divisor"
done
for variant in compact mixed; do
    build_profile "$variant" "${silver[@]}" "$variant"
done
python3 - "$root" <<'PY'
from pathlib import Path
import json, subprocess, sys
root = Path(sys.argv[1])
def files(name):
    d = root / name
    return {p.relative_to(d).as_posix(): p.read_bytes() for p in d.rglob('*')
            if p.is_file() and p.name != 'wide-speed.json'}

for name in ('div4','div8','compact','mixed','stream','wide'):
    base = 'small' if name in ('stream','wide') else 'compact'
    assert files(name)['g_vitattn.spv'] == files(base)['g_vitattn.spv'], name
    if name.startswith('div'):
        for spv in (root / name).glob('g_fswin*.spv'):
            subprocess.run(['spirv-val','--target-env','vulkan1.3',spv],check=True)

for variant, base, count in [('stream', 'small', 4), ('wide', 'small', 21), ('mixed', 'compact', 3)]:
    a, b = files(base), files(variant)
    assert a.keys() == b.keys()
    delta = {k for k in a if a[k] != b[k]}
    assert len(delta) == count and all(k.startswith('g_fswin') and k.endswith('.spv') for k in delta), delta
    if variant == 'stream':
        assert delta == {f'g_fswin{route}{width}.spv' for route in ('pds','pup') for width in (128,256)}
    if variant == 'mixed':
        assert delta == {'g_fswinpup128.spv', 'g_fswinpds256.spv', 'g_fswinpup256.spv'}
    meta = json.loads((root / variant / 'wide-speed.json').read_text())
    assert meta['approximate_relative_to_reference'] == (variant == 'wide')
    assert meta['hidden_fragments_kept'] == 'all'
    for k in delta:
        subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', root / variant / k], check=True)
    print(f'{variant} vs {base} passed with {len(delta)} changed pipelines')
PY
