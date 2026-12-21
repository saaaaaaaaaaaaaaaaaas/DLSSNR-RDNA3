#!/usr/bin/env python3
"""Build an OptiScaler update from the matching runtime files in a Turbo package."""
import hashlib
from pathlib import Path
import sys
import zipfile

import audit_z1e_release as audit


if len(sys.argv) != 3:
    raise SystemExit('usage: build_quality_update.py <assembled package> <output directory>')
pkg, out = map(Path, sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)
path = out / 'Temporal-Quality-z1e.8-OptiScaler-update.zip'
files = {}


def add(dest, src):
    files[dest] = src.read_bytes()


add('game/OptiScaler/plugins/dlssnr-amd.asi', pkg / 'optiscaler/asi/dlssnr-amd.asi')
add('game/dlssnr-amd/nr_present_probe.exe', pkg / 'optiscaler/asi/nr_present_probe.exe')
for folder in audit.NETWORKS:
    # The installer merges these variants into the Silver Ultra directory.
    if folder.startswith('int4/silver-ultra-variants'):
        continue
    dest = 'game/' + folder.removeprefix('int4/') + '/runtime/'
    for f in (pkg / folder / 'temporal').glob('temporal_*.spv'):
        add('game/' + folder.removeprefix('int4/') + '/temporal/' + f.name, f)
    marker = 'temporal/network-history-v1.txt'
    add('game/' + folder.removeprefix('int4/') + '/' + marker, pkg / folder / marker)
    for module in ('runtime_network_history.spv', 'runtime_network_history_fast.spv', 'runtime_seamless_fused.spv', 'runtime_seamless.spv', 'runtime_seamless_pair.spv', 'runtime_flow_lite.spv'):
        source = pkg / folder / 'runtime' / module
        if source.read_bytes() != (pkg / 'dlssnr-amd/shaders/runtime' / module).read_bytes():
            raise ValueError('inconsistent runtime file ' + str(source))
        add(dest + module, source)
for notice in (pkg / 'optiscaler/asi').glob('*.txt'):
    add('licenses/' + notice.name, notice)
add('licenses/Seamless-MIT-LICENSE.txt', pkg / 'dlssnr-amd/shaders/runtime/Seamless-MIT-LICENSE.txt')
add('licenses/LICENSE.txt', pkg / 'DLSSNR-AMD-LICENSE.txt')
for doc in ['Z1E-011-8-RELEASE.md']:
    add(doc, pkg / doc)
for profile in sorted((pkg / 'profiles').glob('*.ini')):
    add('profiles/' + profile.name, profile)
if 'profiles/baseline.ini' not in files:
    raise ValueError('missing comparison profiles')
files['README.txt']=b'''Temporal Quality v0.1.1-z1e.8 for existing RDNA3 v0.1.1-z1e.7 OptiScaler installs on Proton x64.

Close the game. Back up OptiScaler/plugins/dlssnr-amd.asi, dlssnr-amd and
dlssnr-amd.ini. Merge the contents of game/ into the folder with the game EXE.
Keep your model files, OptiScaler installation and INI. Copy the ASI and
all included runtime shaders together. Do not delete the old folders.
For a clean install use the full Turbo archive with install.sh instead.

Open NR Control > Network > Temporal Reconstruction. Network history defaults on.
The profiles are INI fragments. Merge the listed keys into the existing
[Temporal] section, keeping the other sections intact, or use the menu.
Wait several full passes after each change. Restore the backup to roll back.
'''

for name, data in files.items():
    audit.check_package.inspect(name, data)
files['SHA256SUMS'] = ''.join(hashlib.sha256(data).hexdigest() + '  ' + name + '\n'
                              for name, data in files.items()).encode()
with zipfile.ZipFile(path, 'w', compression=zipfile.ZIP_DEFLATED) as archive:
    for name, data in files.items():
        archive.writestr(name, data)
with zipfile.ZipFile(path) as archive:
    for name, data in files.items():
        if archive.read(name) != data:
            raise ValueError('ZIP verification failed for ' + name)
digest = hashlib.sha256(path.read_bytes()).hexdigest()
path.with_suffix('.zip.sha256').write_text(f'{digest}  {path.name}\n')
print(path, len(files), path.stat().st_size)
