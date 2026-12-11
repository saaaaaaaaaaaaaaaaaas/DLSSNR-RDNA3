#!/usr/bin/env python3
"""Enforce Wide's PSNR-loss budget against the same independent NVIDIA frames.

Reads bench_rdna3.py outputs from the Silver Wide qualification directories.
Candidate-vs-Wide PSNR is deliberately not used as a quality-loss metric.
"""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--root', type=Path, required=True)
    ap.add_argument('--max-loss-db', type=float, default=3.0)
    ap.add_argument('--out', type=Path, required=True)
    a = ap.parse_args()
    result = {'reference': 'NVIDIA 310.8.0 matching single-frame captures',
              'metric': 'RGB8 PSNR, peak 255; candidate and Wide use the same reference',
              'max_loss_db': a.max_loss_db, 'cases': {}}
    for folder, extent in [('final-1080p', '1920x1080'), ('reference-1440p', '2560x1440'),
                           ('reference-4k', '3840x2160')]:
        w, h = map(int, extent.split('x'))
        path = a.root / folder
        report = json.loads((path / 'report.json').read_text())
        assert report['extent'] == [w, h]
        inputs = ROOT / 'docs/ngx-verification/310.8.0/single-frame-inputs' / (extent + '.png')
        expected_input = np.asarray(Image.open(inputs).convert('RGBA')).astype(np.float32) / 255
        actual_input = np.fromfile(path / 'input.f32', np.float32).reshape(h, w, 4)
        assert np.array_equal(expected_input, actual_input), 'NVIDIA input mismatch: ' + extent
        ref = np.asarray(Image.open(ROOT / 'docs/ngx-verification/310.8.0/single-frame-outputs' /
                                   (extent + '_nvidia.png')).convert('RGB')).astype(np.float64)
        scores = {}
        for name in ('wide_reference', 'wide_speed', 'wide_budget'):
            raw = np.fromfile(path / ('0-' + name + '.f32'), np.float32).reshape(h, w, 4)
            assert np.isfinite(raw).all()
            rgb = np.rint(np.clip(raw[:, :, :3], 0, 1) * 255).astype(np.float64)
            mse = np.mean((rgb - ref) ** 2)
            scores[name] = float(10 * np.log10(255 ** 2 / mse))
            rows = [r for r in report['runs'] if r['case'] == name]
            assert rows and all(r['deterministic'] for r in rows)
            if name == 'wide_speed':
                assert all(r['exact'] for r in rows), 'exact mode changed float output'
        loss = {k: scores['wide_reference'] - v for k, v in scores.items()}
        assert all(v <= a.max_loss_db for v in loss.values()), (extent, loss)
        result['cases'][extent] = {'psnr_db': scores, 'loss_db': loss}
        print(extent, 'PSNR:', scores, 'loss:', loss)
    a.out.write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()
