#!/usr/bin/env python3
"""Exercise hotfix install, reinstall and interrupted uninstall in a disposable game folder.

Requires --model pointing at the user's CC_SILVER_AARDWOLD.bin; it is never committed.
"""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]

def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--model', type=Path, required=True)
    ap.add_argument('--small', type=Path, help='optional locally owned CC_SMALL_FP8.bin')
    ap.add_argument('--small-ultra-source', type=Path, help='qualification directory containing the int4 generator and small-ultra-data')
    ap.add_argument('--silver-variants', type=Path, help='directory with conservative, wide and maximum shader variants')
    args = ap.parse_args()
    scratch = ROOT / 'build' / 'install-port-test'
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as temp:
        root = Path(temp); pkg = root/'package'; game = root/'game'
        game.mkdir(); (pkg/'dlssnr-amd').mkdir(parents=True); (pkg/'reshade').mkdir()
        shutil.copy2(args.model, pkg/'dlssnr-amd/CC_SILVER_AARDWOLD.bin')
        shutil.copy2(ROOT/'linux/package/install.sh', pkg/'install.sh')
        (pkg/'ini').mkdir()
        subprocess.run(['python3', str(ROOT/'linux/package/make_ini.py'), str(ROOT/'linux/src/pe/nr_pe_config.cpp'), str(pkg/'ini')], check=True, capture_output=True)
        (pkg/'optiscaler/release/OptiScaler/plugins').mkdir(parents=True)
        write(pkg/'optiscaler/release/OptiScaler.dll', b'our scaler')
        write(pkg/'optiscaler/release/OptiScaler.ini', b'[Plugins]\nLoadAsiPlugins=auto\n[Menu]\nFGShortcutKey=auto\n')
        write(pkg/'optiscaler/asi/dlssnr-amd.asi', b'our plugin')
        write(pkg/'optiscaler/asi/nr_present_probe.exe', b'probe')
        write(pkg/'optiscaler/OptiScaler_LICENSE.txt', b'license')
        write(pkg/'optiscaler/OptiScaler_SOURCE.txt', b'source')
        write(pkg/'optiscaler/vulkan-1.dll', b'loader')
        shutil.copy2(ROOT/'linux/package/optiscaler/patch_ini.py', pkg/'optiscaler/patch_ini.py')
        write(game/'dxgi.dll', b'original dxgi')
        write(game/'OptiScaler.ini', b'original config')
        write(game/'OptiScaler/plugins/openrr-amd.asi', b'other plugin')
        write(game/'dlssnr-amd/user-data.txt', b'original NR data')
        def run(*args, ok=True):
            result=subprocess.run(['bash',str(pkg/'install.sh'),str(game),*args],stdin=subprocess.DEVNULL,capture_output=True,text=True)
            if (result.returncode == 0) != ok:
                raise AssertionError(f'{args}: exit {result.returncode}\n{result.stdout}\n{result.stderr}')
            return result
        def install(): run('optiscaler','--model','CC_SILVER_AARDWOLD','--renodx','--no-lumenite')
        def check_originals():
            assert (game/'dxgi.dll').read_bytes()==b'original dxgi'
            assert (game/'OptiScaler.ini').read_bytes()==b'original config'
            assert (game/'OptiScaler/plugins/openrr-amd.asi').read_bytes()==b'other plugin'
            assert (game/'dlssnr-amd/user-data.txt').read_bytes()==b'original NR data'
        run('optiscaler','--optiscaler-dll','../other.dll',ok=False)
        run('remove','--optiscaler-dll','version.dll',ok=False)
        write(game/'version.dll', b'original version')
        result=run('optiscaler','--model','CC_SILVER_AARDWOLD','--renodx','--no-lumenite',
                   '--optiscaler-dll','VERSION.DLL')
        assert 'version=n,b' in result.stdout
        assert (game/'version.dll').read_bytes()==b'our scaler'
        assert (game/'dxgi.dll').read_bytes()==b'original dxgi'
        run('remove');check_originals()
        assert (game/'version.dll').read_bytes()==b'original version'
        install()
        assert (game/'OptiScaler/plugins/openrr-amd.asi').read_bytes()==b'other plugin'
        assert (game/'dlssnr-amd-backup/dxgi.dll').read_bytes()==b'original dxgi'
        install()  # reinstall over our own record must not lose originals or unrelated plugins
        run('remove');check_originals()
        install()
        (game/'dxgi.dll').unlink()
        (game/'dlssnr-amd-backup/dxgi.dll').replace(game/'dxgi.dll')
        run('remove');check_originals()  # partial restore followed by retry
        write(game/'dlssnr-amd-backup/unrestored.txt',b'do not overwrite')
        run('optiscaler','--model','CC_SILVER_AARDWOLD','--renodx','--no-lumenite',ok=False)
        assert (game/'dlssnr-amd-backup/unrestored.txt').read_bytes()==b'do not overwrite'
        check_originals()
        if args.small:
            shutil.rmtree(game/'dlssnr-amd-backup')
            shutil.copy2(args.small,pkg/'dlssnr-amd/CC_SMALL_FP8.bin')
            for source,dest in [('experimental/dlssnr-small-experimental.delta','experimental/dlssnr-small-experimental.delta'),
                                ('experimental/dlssnr-small-experimental.sha256','experimental/dlssnr-small-experimental.sha256'),
                                ('CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.delta','CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.delta'),
                                ('CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.bin.sha256','CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.bin.sha256')]:
                (pkg/dest).parent.mkdir(parents=True,exist_ok=True)
                shutil.copy2(ROOT/'linux/data'/source,pkg/dest)
            for name in ('experimental','CC_SMALL_FP8_OPTIMIZED'):
                shutil.copy2(ROOT/'linux/build/delta_weights.py',pkg/name/'delta_weights.py')
            generator=pkg/'int4/dlssnr-int4-weights';write(generator,b'#!/bin/sh\nexit 1\n');generator.chmod(0o755)
            for name in ('int4','CC_SILVER_AARDWOLD_OPTIMIZED-balanced','CC_SILVER_AARDWOLD_OPTIMIZED-performance','CC_SILVER_AARDWOLD_OPTIMIZED-ultra'):
                (pkg/'int4/dlssnr-amd'/name).mkdir(parents=True)
            run('optiscaler','--model','CC_SMALL_FP8_EXPERIMENTAL','--renodx','--no-lumenite')
            for model,checksum in [('CC_SMALL_FP8_EXPERIMENTAL.bin','experimental/dlssnr-small-experimental.sha256'),
                                   ('CC_SMALL_FP8_OPTIMIZED.bin','CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.bin.sha256')]:
                assert hashlib.sha256((game/'dlssnr-amd'/model).read_bytes()).hexdigest()==(pkg/checksum).read_text().split()[0]
            assert 'Model = CC_SMALL_FP8_EXPERIMENTAL' in (game/'dlssnr-amd.ini').read_text()
            assert not (game/'dlssnr-amd/CC_SMALL_FP8_OPTIMIZED-ultra').exists()
            run('remove');check_originals()
            print('Installer: legacy and optimized small models, RDNA3 without small Ultra PASS')
            if args.silver_variants:
                variants=['conservative','wide','maximum']
                variants.extend(p.name for p in args.silver_variants.glob('wide-*') if p.is_dir())
                for name in variants:
                    shutil.copytree(args.silver_variants/name,pkg/'int4/silver-ultra-variants'/name)
                write(pkg/'int4/dlssnr-amd/CC_SILVER_AARDWOLD_OPTIMIZED-ultra/shaders/g_fswin64.spv',b'stock shader')
                for name in variants:
                    run('optiscaler','--model','CC_SMALL_FP8','--renodx','--no-lumenite','--silver-ultra',name)
                    expected=(pkg/'int4/silver-ultra-variants'/name/'g_fswin64.spv').read_bytes()
                    assert (game/'dlssnr-amd/CC_SILVER_AARDWOLD_OPTIMIZED-ultra/shaders/g_fswin64.spv').read_bytes()==expected
                    for leaf in ('g_fswinpup64.spv','g_fswinpup128.spv','g_fswinpds256.spv','g_attn4.spv','wide-speed.json'):
                        expected=pkg/'int4/silver-ultra-variants'/name/leaf
                        if expected.is_file():
                            assert (game/'dlssnr-amd/CC_SILVER_AARDWOLD_OPTIMIZED-ultra/shaders'/leaf).read_bytes()==expected.read_bytes()
                    run('remove');check_originals()
                run('optiscaler','--model','CC_SMALL_FP8','--renodx','--no-lumenite','--silver-ultra','stock')
                assert (game/'dlssnr-amd/CC_SILVER_AARDWOLD_OPTIMIZED-ultra/shaders/g_fswin64.spv').read_bytes()==b'stock shader'
                run('remove');check_originals()
                run('optiscaler','--model','CC_SMALL_FP8','--renodx','--no-lumenite','--silver-ultra','invalid',ok=False)
                check_originals()
                print('Installer: opt-in Silver Ultra variants PASS')
            if args.small_ultra_source:
                shutil.copy2(args.small_ultra_source/'dlssnr-int4-weights',generator)
                ultra=pkg/'int4/dlssnr-amd/CC_SMALL_FP8_OPTIMIZED-ultra'
                shutil.copytree(args.small_ultra_source/'small-ultra-data',ultra)
                for suffix in ('', '_SINK'):
                    checksum=f'CC_SMALL_FP8_OPTIMIZED_INT4{suffix}.bin.sha256'
                    shutil.copy2(ultra/checksum,pkg/'int4'/checksum)
                run('optiscaler','--model','CC_SMALL_FP8_OPTIMIZED','--renodx','--no-lumenite')
                for suffix in ('', '_SINK'):
                    model=f'CC_SMALL_FP8_OPTIMIZED_INT4{suffix}.bin'
                    assert hashlib.sha256((game/'dlssnr-amd'/model).read_bytes()).hexdigest()==(pkg/'int4'/f'{model}.sha256').read_text().split()[0]
                assert (game/'dlssnr-amd/CC_SMALL_FP8_OPTIMIZED-ultra/shaders/vit-int4.txt').exists()
                run('remove');check_originals()
                print('Installer: Small Ultra and sink INT4 weights PASS')
    print('Installer: plugin coexistence, backup, reinstall and interrupted uninstall PASS')

if __name__ == '__main__':
    main()
