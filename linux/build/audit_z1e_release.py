#!/usr/bin/env python3
"""Audit a model-free RDNA3 Z1 Turbo release and emit its checksum/manifest."""
import argparse
import configparser
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tarfile

import check_package

ROOT = Path(__file__).resolve().parents[2]
NETWORKS = (
    'dlssnr-amd/shaders', 'dlssnr-amd/experimental/shaders', 'dlssnr-amd/CC_SMALL_FP8_OPTIMIZED/shaders',
    'dlssnr-amd/CC_SMALL_FP8_OPTIMIZED-performance/shaders',
    'dlssnr-amd/CC_SILVER_AARDWOLD_OPTIMIZED/shaders',
    'int4/dlssnr-amd/CC_SILVER_AARDWOLD_OPTIMIZED-balanced/shaders',
    'int4/dlssnr-amd/CC_SILVER_AARDWOLD_OPTIMIZED-performance/shaders',
    'int4/dlssnr-amd/CC_SILVER_AARDWOLD_OPTIMIZED-ultra/shaders',
    'int4/dlssnr-amd/CC_SMALL_FP8_OPTIMIZED-ultra/shaders',
    'int4/silver-ultra-variants/conservative',
    'int4/silver-ultra-variants/wide',
    *(f'int4/silver-ultra-variants/wide-{mode}' for mode in ('uniform', 'compact', 'stripe')),
    'int4/silver-ultra-variants/maximum',
)
CONSUMERS = ('reshade/dlssnr_amd.addon64', 'int4/reshade/dlssnr_amd.addon64',
             'optiscaler/asi/dlssnr-amd.asi')


def check_residual_shader(data, name):
    words = struct.unpack('<' + 'I' * (len(data) // 4), data)
    bindings, offsets, i = set(), set(), 5
    while i < len(words):
        n, op = words[i] >> 16, words[i] & 0xffff
        if not n or i + n > len(words):
            raise ValueError('malformed residual shader: ' + name)
        if op == 71 and n == 4 and words[i + 2] == 33:
            bindings.add(words[i + 3])
        if op == 72 and n == 5 and words[i + 3] == 35:
            offsets.add(words[i + 4])
        i += n
    if bindings != set(range(24)) or not {56, 60, 64, 68} <= offsets:
        raise ValueError('residual lighting ABI mismatch: ' + name)


def check_interleaved_motion_shader(data, name):
    words = struct.unpack('<' + 'I' * (len(data) // 4), data)
    bindings, ring, i = set(), False, 5
    fused_id, fused = None, False
    while i < len(words):
        n, op = words[i] >> 16, words[i] & 0xffff
        if not n or i+n > len(words):
            raise ValueError('malformed Interleaved motion shader: ' + name)
        if op == 71 and n == 4 and words[i+2] == 33:
            bindings.add(words[i+3])
        if op == 71 and n == 4 and words[i+2:i+4] == (1, 702):
            fused_id = words[i+1]
        if op == 50 and n == 4 and words[i+2] == fused_id and words[i+3] == 2:
            fused = True
        if op == 72 and n == 5 and words[i+2:i+5] == (7, 35, 44):
            ring = True
        i += n
    if bindings != set(range(18)) or not ring or not fused:
        raise ValueError('Interleaved motion ABI mismatch: ' + name)


def check_temporal_extension(data, name, count, last_offset):
    words = struct.unpack('<' + 'I' * (len(data) // 4), data)
    bindings, offsets, i = set(), set(), 5
    while i < len(words):
        n, op = words[i] >> 16, words[i] & 0xffff
        if not n or i + n > len(words):
            raise ValueError('malformed temporal shader: ' + name)
        if op == 71 and n == 4 and words[i + 2] == 33:
            bindings.add(words[i + 3])
        if op == 72 and n == 5 and words[i + 3] == 35:
            offsets.add(words[i + 4])
        i += n
    if bindings != set(range(count)) or last_offset not in offsets:
        raise ValueError('temporal pair/flow ABI mismatch: ' + name)
    if count in (32, 34) and (not {56, 64, 72, 80} <= offsets or 76 in offsets):
        raise ValueError('pair shader must be rejected by the original host: ' + name)


def check_neural_reconstruction_shader(data, name):
    words = struct.unpack('<' + 'I' * (len(data) // 4), data)
    bindings, strength, i = set(), False, 5
    while i < len(words):
        n, op = words[i] >> 16, words[i] & 0xffff
        if not n or i + n > len(words):
            raise ValueError('malformed neural reconstruction shader: ' + name)
        if op == 71 and n == 4 and words[i + 2] == 33:
            bindings.add(words[i + 3])
        if op == 72 and n == 5 and words[i + 3] == 35 and words[i + 4] == 36:
            strength = True
        i += n
    if bindings != set(range(10)) or not strength:
        raise ValueError('neural reconstruction ABI mismatch: ' + name)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--archive', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    hashes, sizes, markers, ini, binaries = {}, {}, {}, {}, {}
    with tarfile.open(args.archive) as archive:
        for entry in archive:
            if not entry.isfile():
                continue
            name = entry.name.removeprefix('./')
            if name in hashes:
                raise ValueError('duplicate archive member: ' + name)
            data = archive.extractfile(entry).read()
            check_package.inspect(name, data)
            hashes[name] = hashlib.sha256(data).hexdigest()
            sizes[name] = len(data)
            if name.endswith('/gpu-profile.txt'):
                markers[name] = data.decode().strip()
            if name.startswith('ini/') and name.endswith('.ini'):
                ini[name] = data.decode()
            if name in CONSUMERS:
                offset = struct.unpack_from('<I', data, 0x3c)[0]
                if data[offset:offset + 4] != b'PE\0\0' or struct.unpack_from('<H', data, offset + 4)[0] != 0x8664:
                    raise ValueError('release consumer is not x86_64 PE: ' + name)
                binaries[name] = hashes[name]
                if b'Residual shader ABI mismatch' not in data:
                    raise ValueError('runtime lacks the residual ABI guard: ' + name)
                if b'Interleaved motion shader ABI mismatch' not in data:
                    raise ValueError('runtime lacks the Interleaved motion ABI guard: ' + name)
                if b'Neural reconstruction shader ABI mismatch' not in data:
                    raise ValueError('runtime lacks the neural reconstruction ABI guard: ' + name)
                if b'Temporal pair/flow shader ABI mismatch' not in data:
                    raise ValueError('runtime lacks the two-history/flow ABI guard: ' + name)
            if name.endswith('/runtime/runtime_seamless.spv'):
                check_residual_shader(data, name)
            if name.endswith('/runtime/runtime_seamless_pair.spv'):
                check_temporal_extension(data, name, 32, 100)
            if name.endswith('/runtime/runtime_seamless_fused.spv'):
                check_temporal_extension(data, name, 34, 100)
            if name.endswith('/runtime/runtime_flow_lite.spv'):
                check_temporal_extension(data, name, 6, 44)
            if name.endswith(('/renodx/renodx_il_mv.spv', '/wilsjo2/wilsjo2_il_mv.spv')):
                check_interleaved_motion_shader(data, name)
            if name.endswith('/renodx/renodx_ditto_residual.spv'):
                check_neural_reconstruction_shader(data, name)
    expected = {directory + '/gpu-profile.txt' for directory in NETWORKS}
    if set(markers) != expected or set(markers.values()) != {'z1-extreme-turbo'}:
        raise ValueError('all networks must select the Turbo profile')
    small_ultra = 'int4/dlssnr-amd/CC_SMALL_FP8_OPTIMIZED-ultra/shaders/'
    for name in ('rdna3-small-ultra.txt', 'vit-int4.txt',
                 'g_gemmproj4.spv.iu4', 'g_gemmproj4s.spv.iu4', 'g_gemmprojw4.spv.iu4',
                 'g_gemmprojw4s.spv.iu4', 'g_gemmvact4c.spv.iu4',
                 'g_gemmvqkvnorm4.spv.iu4', 'g_gemmvqkvnorms4.spv.iu4'):
        if small_ultra + name not in hashes:
            raise ValueError('missing Small Ultra INT4 marker: ' + name)
    for suffix in ('', '_SINK'):
        name = 'CC_SMALL_FP8_OPTIMIZED_INT4' + suffix + '.bin.sha256'
        calibration = ROOT / 'linux/data/CC_SMALL_FP8_OPTIMIZED-ultra/rdna4' / name
        if hashes.get('int4/' + name) != hashlib.sha256(calibration.read_bytes()).hexdigest():
            raise ValueError('missing or incorrect Small Ultra weights checksum: ' + name)
    if any('/runtime/runtime_reuse_' in name and name.endswith('.spv') for name in hashes):
        raise ValueError('legacy reuse shaders in RDNA3 release')
    residual_names = {directory + '/runtime/runtime_seamless.spv' for directory in NETWORKS}
    if not residual_names.issubset(hashes) or len({hashes[name] for name in residual_names}) != 1:
        raise ValueError('all networks require the same residual lighting shader')
    for directory in NETWORKS:
        if directory + '/temporal/network-history-v1.txt' not in hashes:
            raise ValueError('missing projected history support in ' + directory)
    for module in ('runtime_network_history.spv', 'runtime_network_history_fast.spv', 'runtime_seamless_fused.spv', 'runtime_seamless_pair.spv', 'runtime_flow_lite.spv'):
        names = {directory + '/runtime/' + module for directory in NETWORKS}
        if not names.issubset(hashes) or len({hashes[name] for name in names}) != 1:
            raise ValueError('all networks require identical ' + module)
    if len(binaries) != 3 or len(ini) != 3:
        raise ValueError('missing runtime consumers or installer INIs')
    neural_shader = 'dlssnr-amd/shaders/renodx/renodx_ditto_residual.spv'
    if neural_shader not in hashes:
        raise ValueError('missing neural reconstruction shader')
    peripheral_shaders = {
        'dlssnr-amd/shaders/wilsjo2/wilsjo2_il_mv.spv',
        'dlssnr-amd/shaders/renodx/renodx_il_mv.spv',
        'dlssnr-amd/shaders/renodx/renodx_ditto_unwarp.spv',
        'dlssnr-amd/shaders/renodx/renodx_fov_guides.spv',
        'dlssnr-amd/shaders/renodx/renodx_legacy_encode_fov.spv',
        'dlssnr-amd/shaders/renodx/renodx_v6_encode_fov.spv',
        'dlssnr-amd/shaders/renodx/renodx_look_compose_fov.spv',
        'dlssnr-amd/shaders/frame-reuse/uni_field.spv',
        'dlssnr-amd/shaders/frame-reuse/uni_display.spv',
    }
    if not peripheral_shaders.issubset(hashes):
        raise ValueError('missing peripheral/reuse shaders: ' + ', '.join(sorted(peripheral_shaders - hashes.keys())))
    for name, text in ini.items():
        config = configparser.ConfigParser(interpolation=None)
        config.read_string(text)
        if config.has_section('Reuse') or not config.getboolean('Temporal', 'Enabled') or config.getint('Temporal', 'Interval') != 2:
            raise ValueError('incorrect temporal defaults: ' + name)
        if (config.getint('Temporal', 'HistoryFrames') != 2 or config.getboolean('Temporal', 'OpticalFlowLite') or
                config.getint('Temporal', 'OpticalFlowResolution') != 50):
            raise ValueError('incorrect two-history/flow defaults: ' + name)
        if (config.getint('Temporal','FGMode') != 2 or config.getint('Temporal','ReleaseMs') != 100 or
                config.getfloat('Temporal','FGStabilityStrength') != 1.0):
            raise ValueError('incorrect XeFG defaults in ' + name)
        for key in ['BlendHistories', 'MotionRefinement', 'MultiScale', 'ForceDepthCapture', 'BackgroundLightingCache', 'DarkRegionConfidence', 'BidirectionalMotionValidation', 'TemporalDerivativeLimiter']:
            if config.getboolean('Temporal', key):
                raise ValueError('unexpected temporal default for ' + key)
        for key in ['HoleFill', 'NetworkHistory', 'NetworkHistoryFast', 'FusedHistory', 'NativeHistoryFilter', 'NativeMotionSampling', 'NativeDepthSelection', 'ShadowResidual', 'NoiseAwareHistory', 'DarkExposureGuard', 'DetailContinuity', 'AdaptiveNRTransition', 'DisocclusionProtection', 'TemporalPrediction', 'MotionCompensatedRelease', 'AdaptiveDarkeningLimit']:
            if not config.getboolean('Temporal', key):
                raise ValueError('missing temporal default for ' + key)
        if config.getboolean('RenoDX', 'NRDittoRelight'):
            raise ValueError('Ditto Lighting must default off: ' + name)
        for key, default in (('NRReconstructionLight', 1.25), ('NRReconstructionDetail', 1.25), ('NRDittoSharpness', 1.0)):
            if config.getfloat('RenoDX', key) != default:
                raise ValueError('incorrect neural reconstruction default: ' + name + ' ' + key)
    history_hashes = json.loads((ROOT / "docs/Z1E-011-7-HISTORY.json").read_text())
    qualification = json.loads((ROOT / 'docs/SILVER-WIDE-BOUNDED.json').read_text())
    overrides = json.loads((ROOT / 'docs/Z1E-011-8-SHADERS.json').read_text())
    for mode in ('exact', 'uniform', 'compact', 'stripe'):
        directory = 'wide' if mode == 'exact' else 'wide-' + mode
        prefix = 'int4/silver-ultra-variants/' + directory + '/'
        qualified = qualification['qualified_shader_sha256']['exact']
        for relative, expected in qualified.items():
            expected = overrides.get(mode, {}).get(relative, expected)
            # Wide uses the same bounded probability quantizer as Turbo Ultra.
            if relative == 'g_vitattn.spv':
                expected = '0b52b28d01800b4fb9c0edf76f1846551cabc46dbe226886e5b59e6fcebad4d8'
            # The dense estimator was qualified separately on odd-sized grids.
            if relative == 'temporal/motion_estimate.spv':
                expected = 'e3afadc44ddcad81ab322acf1bf862cfc296f9df243440b20b0f7f0a10627850'
            # Pre and post now accept a projected history. Validate those six
            # shared modules against the tested RDNA3 Ultra adapters separately.
            if relative.startswith('temporal/temporal_'):
                expected = history_hashes[relative]
            if hashes.get(prefix + relative) != expected:
                raise ValueError('release differs from qualified Wide shader: ' + prefix + relative)
        marker = prefix + 'wide-speed.json'
        if marker not in hashes:
            raise ValueError('missing Wide optimization marker: ' + directory)
    license_name = 'dlssnr-amd/shaders/runtime/Seamless-MIT-LICENSE.txt'
    license_hash = hashlib.sha256((ROOT / 'linux/shaders/passes/include/seamless/LICENSE.txt').read_bytes()).hexdigest()
    if hashes.get(license_name) != license_hash or 'Turbo-Temporal.txt' not in hashes:
        raise ValueError('missing reference license or profile notice')
    shader_names = []
    for directory in NETWORKS:
        for name in hashes:
            if name.startswith(directory + '/') and name.endswith('.spv'):
                relative = Path(name).relative_to(directory)
                if len(relative.parts) == 1 or relative.parts[0] in ('temporal', 'runtime') or name == neural_shader:
                    shader_names.append(name)
    shader_names = sorted(set(shader_names) | peripheral_shaders)
    # Only private audit files are extracted, never anything into a game folder.
    scratch = args.out / '.audit'
    scratch.mkdir(exist_ok=False)
    try:
        with tarfile.open(args.archive) as archive:
            wanted = set(shader_names) | set(CONSUMERS)
            for entry in archive:
                name = entry.name.removeprefix('./')
                if name in wanted:
                    target = scratch / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(archive.extractfile(entry).read())
        for name in shader_names:
            subprocess.run(['spirv-val', '--target-env', 'vulkan1.3', str(scratch / name)], check=True)
        for name in CONSUMERS:
            info = subprocess.check_output(['x86_64-w64-mingw32-objdump', '-p', str(scratch / name)]).decode()
            if any('vulkan-1.dll' in line.lower() for line in info.splitlines() if 'DLL Name:' in line):
                raise ValueError('static Vulkan import: ' + name)
    finally:
        shutil.rmtree(scratch)
    target = args.out / args.archive.name
    if target.resolve() != args.archive.resolve():
        shutil.copy2(args.archive, target)
    digest = hashlib.sha256(target.read_bytes()).hexdigest()
    target.with_suffix('.gz.sha256').write_text(f'{digest}  {target.name}\n')
    record = {
        'archive': target.name, 'sha256': digest, 'bytes': target.stat().st_size,
        'source': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT).decode().strip(),
        'version': subprocess.check_output(['bash', 'linux/build/version.sh'], cwd=ROOT).decode().strip(),
        'target': 'RDNA3 / ROG Ally Z1 Extreme / Linux-Proton x86_64',
        'profile': 'z1-extreme-turbo', 'model_free': True, 'files': len(hashes),
        'spirv_val_passed': len(shader_names), 'runtime_consumer_sha256': binaries,
        'residual_lighting_abi': {'descriptors': 24, 'push_bytes': 72,
                                  'shader_sha256': hashes[next(iter(residual_names))],
                                  'matching_network_folders': len(residual_names)},
        'temporal_pair_abi': {'descriptors': 32, 'push_bytes': 104, 'history_frames': 2},
        'optical_flow_lite_abi': {'descriptors': 6, 'push_bytes': 48, 'default_enabled': False, 'default_resolution_percent': 50},
        'wide_core_matches_gpu_qualification': True, 'projected_history_sha256': history_hashes,
        'file_sha256': hashes, 'file_bytes': sizes,
        'qualification': 'Existing Motion and full-NR validation; real game/HDR/FG x4 presentation unverified',
    }
    (args.out / 'release-manifest.json').write_text(json.dumps(record, indent=2) + '\n')
    print(f'PASS: {len(hashes)} files, {len(shader_names)} validated shaders, model-free Turbo x86_64')
    print(f'{digest}  {target.name}')


if __name__ == '__main__':
    main()
