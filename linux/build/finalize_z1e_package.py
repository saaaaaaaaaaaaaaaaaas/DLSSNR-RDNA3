#!/usr/bin/env python3
"""Finish an assembled Turbo package without rebuilding its runtime consumers."""
import argparse
from pathlib import Path
import shutil

from audit_z1e_release import NETWORKS, ROOT, check_residual_shader, check_temporal_extension


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('package', type=Path)
    args = ap.parse_args()
    package = args.package.resolve()
    if not package.is_relative_to(ROOT):
        ap.error('package must be inside this worktree')
    for directory in NETWORKS:
        if (package / directory / 'gpu-profile.txt').read_text().strip() != 'z1-extreme-turbo':
            ap.error('all network variants must already use the Turbo profile')
    source = package / NETWORKS[0] / 'runtime'
    check_residual_shader((source / 'runtime_seamless.spv').read_bytes(), str(source))
    for module, count, offset in (('runtime_seamless_pair.spv', 32, 100), ('runtime_flow_lite.spv', 6, 44)):
        check_temporal_extension((source / module).read_bytes(), str(source / module), count, offset)
    # The runtime normally resolves adapters from the base network. Also ship
    # identical adapters with every variant, so partial shader updates cannot
    # leave a stale residual ABI in a variant folder.
    for directory in NETWORKS[1:]:
        shutil.copytree(source, package / directory / 'runtime', dirs_exist_ok=True)
    for name in ('RDNA3-PORT-0.1.2.md', 'Z1E-011-8-RELEASE.md', 'Z1E-011-7-RELEASE.md', 'RESIDUAL-STABILITY.md', 'RESIDUAL-STABILITY-VALIDATION.json',
                 'SILVER-WIDE-BOUNDED.md', 'SILVER-WIDE-BOUNDED.json',
                 'TEMPORAL-PAIR-FLOW.md', 'TEMPORAL-PAIR-FLOW-VALIDATION.json'):
        shutil.copy2(ROOT / 'docs' / name, package / name)
    # Merge these fragments into [Temporal] only, preserving network settings.
    profiles = package / 'profiles'
    profiles.mkdir(exist_ok=True)
    keys = ['BlendHistories', 'MotionRefinement', 'MultiScale', 'NativeHistoryFilter', 'NativeMotionSampling', 'ForceDepthCapture', 'NativeDepthSelection', 'ShadowResidual', 'NoiseAwareHistory', 'DarkExposureGuard']
    for name, mask in [('baseline', 0), ('balanced', 5), ('balanced-motion', 7), ('balanced-dark', 5 | (7 << 7))]:
        header = '[Temporal]\nEnabled = 1\nInterval = 2\nHistoryFrames = 2\nHoleFill = 1\nOpticalFlowLite = 0\nConfidence = 0\nNetworkHistory = 1\nNetworkHistoryFast = 1\nFusedHistory = 1\n'
        text = header + ''.join(f'{key} = {(mask >> bit) & 1}\n' for bit, key in enumerate(keys))
        (profiles / f'{name}.ini').write_text(text)
    print('Finalized Turbo package: matching adapter folders and stability documentation')


if __name__ == '__main__':
    main()
