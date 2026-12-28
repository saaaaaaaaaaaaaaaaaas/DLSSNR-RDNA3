#!/usr/bin/env python3
"""Summarize run_sequence logs as CSV. FPS covers only the timestamped GPU work.

Use RUN_SEQUENCE_BENCH=1 RUN_SEQUENCE_INPUT_PERIOD=24 for a repeated fixture
with no output readback. Supply motion for index zero when repeating. Warmup
and measured lengths should both span whole NR intervals. Resident VRAM is
sampled at frame 12 and at the end, not an allocation high-water mark.
"""
import argparse
import csv
from pathlib import Path
import re
from statistics import mean
import sys


def metrics(path, warmup):
    log = path.read_text()
    cadence = re.search(r'cadence full (\d+) reconstructed (\d+) unexpected (\d+)', log)
    if not cadence or int(cadence[3]):
        raise ValueError(f'{path}: incomplete or unexpected cadence')
    reused = {int(i): 'mixed' if value == 'mixed' or (value == 'yes' and int(dispatches)) else value
              for i, value, dispatches in
              re.findall(r'^\s*(\d+)\s+(yes|no|mixed)\s+(?:yes|no)\s+(\d+)\s+', log, re.M)}
    stamps = re.findall(r'^gpu frame (\d+) ([.0-9]+) ms', log, re.M)
    if [int(i) for i, _ in stamps] != list(range(len(stamps))) or len(stamps) <= warmup:
        raise ValueError(f'{path}: missing or insufficient GPU timestamps')
    times = [(reused[int(i)], float(t)) for i, t in stamps[warmup:]]
    resident = [int(v) for v in re.findall(r'drm-resident-vram:\s+(\d+) KiB', log)]
    avg = mean(t for _, t in times)
    row = [path, len(times), round(avg, 4), round(1000 / avg, 3)]
    for skip in ('no', 'yes', 'mixed'):
        group = [t for reused_frame, t in times if reused_frame == skip]
        row.extend([len(group), round(mean(group), 4) if group else ''])
    return row + [round(max(resident) / 1024, 3) if resident else '']


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--warmup', type=int, default=12)
    parser.add_argument('logs', type=Path, nargs='+')
    args = parser.parse_args()
    if args.warmup < 0:
        parser.error('warmup must be non-negative')
    out = csv.writer(sys.stdout)
    out.writerow(['log', 'frames', 'gpu_ms', 'gpu_fps', 'full', 'full_ms',
                  'reused', 'reuse_ms', 'mixed', 'mixed_ms', 'max_sampled_client_vram_mib'])
    for file in args.logs:
        out.writerow(metrics(file, args.warmup))
