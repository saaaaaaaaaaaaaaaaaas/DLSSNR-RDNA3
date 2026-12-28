#!/usr/bin/env python3
"""Read Linux memory and AMD load counters alongside the DD2 NR log. Stop with Ctrl+C."""
import csv
import datetime
from pathlib import Path
import sys
import time


def read(path):
    try:
        return Path(path).read_text()
    except OSError:
        return ''


def collect(gpu):
    info = {row.split(':')[0]: int(row.split()[1]) for row in read('/proc/meminfo').splitlines()}
    vm = dict(row.split() for row in read('/proc/vmstat').splitlines())
    counters = [int(vm[key]) if key in vm else None for key in ('pswpin', 'pswpout', 'pgmajfault')]
    for kind in ('memory', 'io', 'cpu'):
        lines = read('/proc/pressure/' + kind).splitlines()
        counters.append(int(lines[0].split('total=')[-1]) if lines else None)
    current = [info[k] // 1024 if k in info else '' for k in ('MemAvailable', 'SwapFree')]
    for key in ('mem_info_vram_used', 'mem_info_gtt_used', 'gpu_busy_percent'):
        value = read(gpu / key).strip()
        current.append(int(value) // (1 if key == 'gpu_busy_percent' else 1048576) if value else '')
    return current, counters


def main():
    game = Path.home() / '.local/share/Steam/steamapps/common/Dragons Dogma 2'
    log = game / 'dlssnr-amd.log'
    gpu = next((p.parent for p in Path('/sys/class/drm').glob('card*/device/mem_info_vram_used')), Path('/nonexistent'))
    out = Path.cwd() / time.strftime('dd2-stall-%Y%m%d-%H%M%S.csv')
    print(out, flush=True)
    with out.open('x', newline='') as stream:
        csvout = csv.writer(stream)
        csvout.writerow('time dt_ms available_MiB swap_free_MiB VRAM_MiB GTT_MiB gpu_pct swap_in_pages swap_out_pages major_faults memory_pressure_us io_pressure_us cpu_pressure_us NR_events'.split())
        offset = log.stat().st_size if log.exists() else 0
        _, prev = collect(gpu)
        last = time.monotonic()
        while True:
            time.sleep(.5)
            current, counters = collect(gpu)
            now = time.monotonic()
            events = []
            try:
                with log.open('rb') as f:
                    if f.seek(0, 2) < offset:
                        offset = 0
                    f.seek(offset)
                    for line in f:
                        if any(key in line for key in (b'Temporal options', b'no frame (Present)', b'passed the frame', b'Temporal depth', b'seamless N=')):
                            events.append(line.decode(errors='replace').strip())
                    offset = f.tell()
            except OSError:
                pass
            csvout.writerow([datetime.datetime.now().isoformat(timespec='milliseconds'), round(1000*(now-last)), *current,
                             *(a-b if a is not None and b is not None else '' for a,b in zip(counters,prev)), ' | '.join(events)])
            stream.flush()
            if '--once' in sys.argv:
                return
            last, prev = now, counters


if __name__ == '__main__':
    try:
        main()
    except KeyboardInterrupt:
        pass
