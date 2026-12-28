"""Run the real network on a generated sequence with a local installed model."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

import numpy as np

from motion_scene import generate


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run_sequence', type=Path)
    parser.add_argument('root', type=Path, help='parent of dlssnr-amd with weights and matching shaders')
    parser.add_argument('--width', type=int, default=640)
    parser.add_argument('--height', type=int, default=360)
    args = parser.parse_args()
    w, h = args.width, args.height
    with TemporaryDirectory() as tmp:
        scene = Path(tmp) / 'scene'
        generate(scene, w, h)

        hashes = {}

        def run(interval, enabled, pre=1, post=1, fast=0, fused=0):
            # Hash equivalent transports independently of wall time. temporal_quality tests timed Release.
            env = dict(os.environ, RUN_SEQUENCE_RELEASE_MS='0', RUN_SEQUENCE_NETWORK_HISTORY=str(enabled), RUN_SEQUENCE_QUALITY='1',
                       RUN_SEQUENCE_FUSED=str(fused), RUN_SEQUENCE_NETWORK_FAST=str(fast), RUN_SEQUENCE_HALF_OUT=str(scene / 'out-%02d.f16'),
                       RUN_SEQUENCE_PRE=str(pre), RUN_SEQUENCE_POST=str(post), RUN_SEQUENCE_CUT='13',
                       RUN_SEQUENCE_DEPTH=str(scene / 'depth-%02d.f32'))
            trace = subprocess.check_output([
                args.run_sequence.resolve(), args.root.resolve(), str(w), str(h), '24', str(interval),
                scene / 'in-%02d.rgba8', scene / 'motion-%02d.f32', scene / 'out-%02d.rgba8'
            ], env=env, text=True)
            if fast:
                assert 'NetworkHistoryFast active' in trace
            if fused:
                assert 'FusedHistory active' in trace
            hashes[interval, fast, fused] = [hashlib.sha256((scene / f'out-{i:02}.f16').read_bytes()).digest()
                                      for i in range(24)]
            if interval > 1:
                full = 24 // interval
                assert f'cadence full {full} reconstructed {24-full} unexpected 0' in trace
                # A cut on a skipped frame invalidates the whole chain through
                # the first new inference. The trace reports gate eligibility.
                expected = [i for i in range(interval, 24, interval)
                            if enabled and not i-interval < 13 <= i]
                assert [int(i) for i in re.findall(r'history frame (\d+) consumed 1', trace)] == expected
            return np.stack([np.fromfile(scene / f'out-{i:02}.rgba8', np.uint8).reshape(h, w, 4)[:, :, :3]
                             for i in range(24)])

        reference = run(1, 0)
        for n in (2, 3, 4):
            off, on = run(n, 0), run(n, 1)
            run(n, 1, fast=1)
            run(n, 1, fast=1, fused=1)
            assert hashes[n, 0, 0] == hashes[n, 1, 0] == hashes[n, 1, 1], f'FP16 output differs at interval {n}'
            assert np.array_equal(off[:n], on[:n])
            assert not np.array_equal(off[n:], on[n:])
            if n == 2:
                assert np.array_equal(off, run(n, 1, 0, 0))
                for single in (run(n, 1, 0, 1), run(n, 1, 1, 0)):
                    assert not np.array_equal(single, off) and not np.array_equal(single, on)
            for label, output in [('off', off), ('on', on)]:
                error = output.astype(np.float32) - reference
                y = error @ np.array([.2126, .7152, .0722], np.float32)
                jumps = []
                for i in range(n, 24, n):
                    if i-n < 13 <= i:
                        continue
                    mv = np.fromfile(scene / f'motion-{i:02}.f32', np.float32).reshape(h, w, 2)
                    py, px = np.indices((h, w))
                    x, z = np.rint(px + mv[:, :, 0]*w), np.rint(py + mv[:, :, 1]*h)
                    keep = (x >= 0) & (x < w) & (z >= 0) & (z < h)
                    previous = y[i-1, z[keep].astype(int), x[keep].astype(int)]
                    jumps.append(np.abs(y[i][keep] - previous).mean())
                print(f'N={n} {label} RGB MAE {np.abs(error).mean():.4f} '
                      f'motion-compensated luma jump error {np.mean(jumps):.4f}')


if __name__ == '__main__':
    main()
