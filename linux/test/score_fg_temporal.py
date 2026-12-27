"""Compare fixed-cadence reconstruction against full NR on the Motion fixture.

The generated notifications exercise cadence only. No interpolator is run.
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess

import numpy as np
from motion_scene import generate


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('runner', type=Path)
    parser.add_argument('root', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--width', type=int, default=512)
    parser.add_argument('--height', type=int, default=288)
    parser.add_argument('--intervals', type=int, nargs='+', default=[2, 3, 4])
    parser.add_argument('--masks', type=int, nargs='+', default=[0, 15],
                        help='1 continuity, 2 transition, 4 disocclusion, 8 prediction, '
                             '16 background, 32 release, 64 dark confidence, 128 motion check, '
                             '256 derivative, 512 darkening. Add for combinations.')
    parser.add_argument('--rounds', type=int, default=1)
    args = parser.parse_args()
    w, h = args.width, args.height
    out = args.out
    scene = out / 'motion'
    generate(scene, w, h)
    if not set(args.intervals) <= {2,3,4} or not all(0<=m<1024 for m in args.masks):
        parser.error('Expected N2 to N4 and masks 0 to 1023')
    frames = range(24)
    py, px = np.indices((h, w))
    exposed = np.stack([np.fromfile(scene/f'exposed-{i:02}.u8', np.uint8).reshape(h,w)>0 for i in frames])
    def run(n, mask, r):
        env = dict(os.environ, RUN_SEQUENCE_FG4='1', RUN_SEQUENCE_FG_EFFECTS=str(mask),
                   RUN_SEQUENCE_HALF_OUT=str(out/'out-%02d.f16'), RUN_SEQUENCE_CUT='13',
                   RUN_SEQUENCE_DEPTH=str(scene/'depth-%02d.f32'))
        log = out/f'n{n}-m{mask}-r{r}.log'
        with log.open('w') as stream:
            subprocess.run([args.runner.resolve(), args.root.resolve(), str(w), str(h), '24', str(n),
                            scene/'in-%02d.rgba8', scene/'motion-%02d.f32', out/'out-%02d.rgba8'],
                           env=env, stdout=stream, stderr=subprocess.STDOUT, check=True)
        trace = log.read_text()
        if n > 1:
            assert f'cadence full {24//n} reconstructed {24-24//n} unexpected 0' in trace
        if env.get('RUN_SEQUENCE_LAYERS') == '3':
            assert 'optimized 1 layers 3 int4 1' in trace, 'wrong network'
        times = [float(t) for t in re.findall(r'gpu frame \d+ ([\d.]+) ms', trace)]
        assert len(times) == 24
        rgb = np.stack([np.fromfile(out/f'out-{i:02}.f16',np.float16).reshape(h,w,4)[:,:,:3] for i in frames])
        assert np.isfinite(rgb).all()
        return rgb, times

    ref, _ = run(1, 0, 0)
    ref_luma = ref[:,:,:,:3].astype(np.float32) @ np.array([.2126,.7152,.0722], np.float32)
    records = []
    for r in range(args.rounds):
        for n in args.intervals:
            for mask in args.masks[::(-1 if r%2 else 1)]:
                rgb, times = run(n, mask, r)
                err = (rgb.astype(np.float32)-ref)*255
                y = err @ np.array([.2126,.7152,.0722],np.float32)
                jumps = [[] for _ in range(n)]
                edges = []
                for i in range(1,24):
                    if i==13:
                        continue
                    mv = np.fromfile(scene/f'motion-{i:02}.f32',np.float32).reshape(h,w,2)
                    x,z = np.rint(px+mv[:,:,0]*w),np.rint(py+mv[:,:,1]*h)
                    keep = (x>=0)&(x<w)&(z>=0)&(z<h)&~exposed[i]
                    delta = y[i][keep]-y[i-1,z[keep].astype(int),x[keep].astype(int)]
                    jumps[i%n].append(float(np.abs(delta).mean()))
                    edge = np.abs(np.diff(ref_luma[i],axis=1))>.05
                    edges.append(np.abs(np.diff(y[i],axis=1))[edge])
                row = dict(n=n, mask=mask, run=r, mae=float(np.abs(err).mean()),
                           jump=float(np.mean(sum(jumps,[]))), phases=[float(np.mean(a)) for a in jumps],
                           exposed=float(np.abs(err[exposed]).mean()), edge=float(np.concatenate(edges).mean()),
                           skip_ms=float(np.median([t for i,t in enumerate(times) if i>=4 and i%n])),
                           full_ms=float(np.median([t for i,t in enumerate(times) if i>=4 and not i%n])))
                records.append(row)
                print(json.dumps(row),flush=True)
                (out/'report.json').write_text(json.dumps(records,indent=2)+'\n')


if __name__ == '__main__':
    main()
