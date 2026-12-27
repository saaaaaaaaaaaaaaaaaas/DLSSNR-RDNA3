#!/usr/bin/env python3
"""Build the Linux network for one GPU architecture from linux/shaders/<arch>/pipelines.json.

    build_network.py <arch> [--int4 | --performance | --ultra | --optimized | --experimental] [--profile PROFILE] [--out DIR] [--check DIR]
    build_network.py <arch> [--network NAME] [--out DIR] [--check DIR]

Writes (default build/linux/<arch>/network, with --network build/linux/<arch>/network-NAME):
    g_<name>.spv + the four marker files   the network, what --spv-dir points at
    runtime/                                 the arch-neutral passes (linux/shaders/passes)
    g_<name>_grade.spv                      style_grade: the post block with the Natural/Cinematic grade
    g_<name>_grade_accel.spv                the same grade in closed form ([Network] Style Grade Acceleration)
    temporal/                                the temporal variants (+ their _grade twins) and the motion estimator

The host must be compiled with the same constants: linux/build/arch/<arch>.sh.
Without --network: the network of CC_SMALL_FP8 and CC_SILVER_AARDWOLD. --network NAME: pipelines.json with
pipelines-NAME.json applied, NAME one of
CC_SILVER_AARDWOLD_OPTIMIZED: CC_SILVER_AARDWOLD_OPTIMIZED at Optimized layers Quality (the same host).
CC_SILVER_AARDWOLD_OPTIMIZED-balanced: at Balanced, with its int4 layers (the host built with NR_INT4=1); also the
host's g_<name>.spv.iu4 markers and hs-pipelines.txt (the pipelines built with the hard-swish, for the host's guard).
CC_SILVER_AARDWOLD_OPTIMIZED-performance / CC_SILVER_AARDWOLD_OPTIMIZED-ultra: at Performance / Ultra Performance (as
-balanced).
CC_SMALL_FP8_OPTIMIZED: CC_SMALL_FP8_OPTIMIZED at Optimized layers Quality (the same host).
CC_SMALL_FP8_OPTIMIZED-performance: at Performance: its "new" pipelines may name a source of their own, and its
"markers" are written too (vit-kv-pool.txt: the ViT heads whose keys and values are pooled, read by the host).
CC_SMALL_FP8_OPTIMIZED-ultra: at Ultra Performance: Performance plus the ViT's int4 layers, with the g_<name>.spv.iu4
markers but no hs-pipelines.txt (Performance's weights carry the hard-swish scale already).
Each of them: the network and temporal/ (the runtime passes are the default network's), fixed-attention.txt (the
pipelines whose fixed probability tables the host writes), and when the overlay says so const-heads.txt (the host
proves and marks the constant C=512 attention heads, NR_CONSTH) and block-routes.txt (blocks whose layers run on a
pipeline of their own: "<suffix> <kernel>... : <block>...", from the overlay's "routes").
--check DIR compares every network SPV and marker with DIR byte for byte and
lists the differences (exit 1 if any).
--profile z1-extreme (RDNA3 only) changes the selected pipeline defines after the
model overlay; derived INT4 pipelines remain untouched. NR_SHADER_PROFILE sets
the default for package builds. Generic builds retain their existing SPIR-V bytes.
--profile z1-extreme-turbo explicitly permits image-changing
C32 arithmetic. Turbo relaxes all e4m3
rounding sites in those pipelines. It inherits the exact Z1 scheduling profile.
--ultra-mlp-divisor 2/4/8 (RDNA3 Silver Ultra only) additionally prunes each multi-head
MLP hidden prefix at fixed physical weight strides. It changes the network, preserves
the input/output/attention paths and writes a separate speed-candidate.json marker.
--ultra-wide-speed [exact|uniform|compact|stripe|mixed|budget] streams the Wide MLP. Exact, uniform,
compact and stripe retain all products. Uniform broadcasts wave IDs in persistent C128
and C256 encoder and decoder kernels. Compact adds a single QKV projection body for INT4
attention to reduce register spills while retaining boundary handling.
Mixed uses striped LDS for the C128 decoder and pairs INT4 expansion
fragments in persistent C256. Stripe adds a four-channel LDS layout to C256 and decoder C128. Budget keeps two of eight hidden
fragments in the persistent C64 decoder. All preserve packed weight layouts.
--small-ultra-speed stream|wide ports streaming and uniform wave IDs to Small
Ultra Turbo. Stream keeps the FP8 rounding sites. Wide retains FP16 at
C64/C128/C256 and changes the picture.
The Small-specific ViT and INT4 recovery tables stay in use.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

R = Path(__file__).resolve().parents[2]
# the runtime's own passes around the network (it runs the network only: the composition is RenoDX's stage's and the
# wilsjo2 flow's): the alpha restore and the depth guide's copy
RUNTIME = ['runtime_alpha', 'runtime_depth', 'runtime_blit',
           'runtime_reuse_store', 'runtime_reuse_motion', 'runtime_reuse_warp', 'runtime_reuse_stat']
MOTION = ['motion_luma', 'motion_estimate']
PROFILES = ('generic', 'z1-extreme', 'z1-extreme-turbo')


def apply_profile(table, changes):
    """Override defines by name, after model overlays; derived INT4 kernels stay separate."""
    unknown = set(changes) - set(table['pipelines'])
    if unknown:
        raise ValueError('profile changes unknown pipelines: ' + ', '.join(sorted(unknown)))
    for name, defines in changes.items():
        keys = {d.split('=')[0] for d in defines}
        entry = table['pipelines'][name]
        entry['defines'] = [d for d in entry['defines'] if d.split('=')[0] not in keys] + defines


def profile_changes(arch, name, seen=()):
    if name == 'generic':
        return {}
    if name not in PROFILES or name in seen:
        raise ValueError('invalid or cyclic profile inheritance: ' + name)
    config = json.loads((R / 'linux/shaders' / arch / 'profiles' / f'{name}.json').read_text())
    changes = profile_changes(arch, config.get('inherit', 'generic'), seen + (name,))
    for kernel, defines in config['change'].items():
        keys = {d.split('=')[0] for d in defines}
        changes[kernel] = [d for d in changes.get(kernel, []) if d.split('=')[0] not in keys] + defines
    return changes

# --network: CC_SILVER_AARDWOLD_OPTIMIZED's levels, then CC_SMALL_FP8_OPTIMIZED's (pipelines-<name>.json each)
NETWORKS = ['CC_SILVER_AARDWOLD_OPTIMIZED', 'CC_SILVER_AARDWOLD_OPTIMIZED-balanced', 'CC_SILVER_AARDWOLD_OPTIMIZED-performance',
            'CC_SILVER_AARDWOLD_OPTIMIZED-ultra', 'CC_SMALL_FP8_OPTIMIZED', 'CC_SMALL_FP8_OPTIMIZED-performance',
            'CC_SMALL_FP8_OPTIMIZED-ultra']
SILVER_AARDWOLD_INT4 = NETWORKS[1:4]   # with int4 layers: the iu4 markers and hs-pipelines.txt

# Every glslang run of this build is queued (glslang) and run at the end (run_queued), NR_SHADER_JOBS at a time - by
# default the CPUs shared with the steps linux/build/parallel.sh runs beside this one (CPUs / its NR_JOBS); each run
# writes a file of its own, so the outputs do not depend on the order. A failure stops the build with that compiler's
# messages (the first failure in queue order).
_queue = []


def _jobs():
    if os.environ.get('NR_SHADER_JOBS'):
        return max(1, int(os.environ['NR_SHADER_JOBS']))
    return max(1, (os.cpu_count() or 1) // max(1, int(os.environ.get('NR_JOBS') or 1)))


def run_queued():
    work, _queue[:] = list(_queue), []
    with ThreadPoolExecutor(_jobs()) as pool:
        for f in [pool.submit(_compile, *a, **k) for a, k in work]:
            f.result()


def glslang(*a, **k):
    _queue.append((a, k))


def _compile(arch, src, defines, out):
    cmd = [str(R / 'toolchain/glslang/bin/glslang'), '-V', '--target-env', 'vulkan1.3',
           '-I' + str(R / 'linux/shaders' / arch / 'include'), '-I' + str(R / 'linux/shaders/passes/include')]
    cmd += ['-D' + d for d in defines] + [str(src), '-o', str(out)]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f'glslang failed on {src}:\n{r.stdout}{r.stderr}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('arch')
    ap.add_argument('--int4', action='store_true')
    ap.add_argument('--legacy-int4', action='store_true', help='RDNA3 legacy network for unchanged golden checks')
    ap.add_argument('--performance', action='store_true')
    ap.add_argument('--ultra', action='store_true')
    ap.add_argument('--ultra-f16-widths', type=int, choices=(64,128,256), nargs='+', default=[])
    ap.add_argument('--ultra-mlp-divisor', type=int, choices=(1,2,4,8), default=1,
                    help='opt-in Silver Ultra approximation: reduce multi-head hidden width; original packed strides stay intact')
    ap.add_argument('--ultra-wide-speed', choices=('exact','budget','uniform','compact','stripe','mixed'), nargs='?', const='exact',
                    help='stream Silver Ultra Wide; uniform scalarizes wave IDs, compact also reduces attention spills, stripe adds LDS tiling, budget reduces the C64 decoder MLP')
    ap.add_argument('--small-ultra-speed', choices=('stream', 'wide'),
                    help='Small Ultra Turbo only, stream Swin MLPs with original rounding or FP16 Wide')
    ap.add_argument('--optimized', action='store_true')
    ap.add_argument('--experimental', action='store_true')
    ap.add_argument('--profile', choices=PROFILES,
                    default=os.environ.get('NR_SHADER_PROFILE', 'generic'),
                    help='shader tuning; NR_SHADER_PROFILE propagates it through package builds')
    ap.add_argument('--network', choices=NETWORKS)
    ap.add_argument('--out', type=Path)
    ap.add_argument('--check', type=Path)
    a = ap.parse_args()
    if a.ultra_f16_widths and (a.arch != 'rdna3' or not (a.ultra or a.network == 'CC_SILVER_AARDWOLD_OPTIMIZED-ultra')):
        ap.error('--ultra-f16-widths requires RDNA3 Silver Ultra')
    if a.ultra_mlp_divisor != 1 and (a.arch != 'rdna3' or not (a.ultra or a.network == 'CC_SILVER_AARDWOLD_OPTIMIZED-ultra')):
        ap.error('--ultra-mlp-divisor requires RDNA3 Silver Ultra')
    if a.ultra_wide_speed and (a.arch != 'rdna3' or not (a.ultra or a.network == 'CC_SILVER_AARDWOLD_OPTIMIZED-ultra')
                              or set(a.ultra_f16_widths) != {64,128,256} or a.ultra_mlp_divisor != 1
                              or a.profile != 'z1-extreme-turbo'):
        ap.error('--ultra-wide-speed requires RDNA3 Silver Ultra, Turbo, all three FP16 Wide widths and no pruning')
    if a.small_ultra_speed:
        if (a.arch != 'rdna3' or a.network != 'CC_SMALL_FP8_OPTIMIZED-ultra'
                or a.profile != 'z1-extreme-turbo'):
            ap.error('--small-ultra-speed requires RDNA3 Small Ultra and z1-extreme-turbo')
        if a.small_ultra_speed == 'wide':
            a.ultra_f16_widths = [64, 128, 256]
            a.ultra_wide_speed = 'uniform'
    if a.profile not in PROFILES:
        ap.error('unknown NR_SHADER_PROFILE: ' + a.profile)
    if a.profile != 'generic' and a.arch != 'rdna3':
        ap.error('Z1 profiles require rdna3')
    if a.profile != 'generic' and a.legacy_int4:
        ap.error('legacy INT4 keeps the generic profile')
    table = json.loads((R / 'linux/shaders' / a.arch / 'pipelines.json').read_text())
    if a.legacy_int4 + a.int4 + a.performance + a.ultra + a.optimized + a.experimental + bool(a.network) > 1:
        sys.exit('choose at most one network overlay')
    overlay = ('int4-legacy' if a.legacy_int4 else 'int4' if a.int4 else 'performance' if a.performance else 'ultra' if a.ultra else 'optimized' if a.optimized
               else 'experimental' if a.experimental else a.network or '')
    # RDNA3's fitted silver overlays preserve its validated gfx11 kernels and routes.
    if a.arch == 'rdna3' and a.network:
        overlay = {'CC_SILVER_AARDWOLD_OPTIMIZED': 'optimized',
                   'CC_SILVER_AARDWOLD_OPTIMIZED-balanced': 'int4',
                   'CC_SILVER_AARDWOLD_OPTIMIZED-performance': 'performance',
                   'CC_SILVER_AARDWOLD_OPTIMIZED-ultra': 'ultra'}.get(a.network, overlay)
    if overlay:
        i4 = json.loads((R / 'linux/shaders' / a.arch / f'pipelines-{overlay}.json').read_text())
        default = table['pipelines']
        def derive(e, c):
            return dict(e, defines=[x for x in e['defines'] if x not in c.get('remove', [])] + c.get('add', []))
        assert not set(i4['change']) - set(default), 'pipelines-%s.json changes unknown pipelines' % overlay
        table['pipelines'] = {k: derive(e, i4['change'].get(k, {})) for k, e in default.items()}
        # a new pipeline: a base pipeline's source and defines plus "add", or a source of its own with its own defines
        table['pipelines'].update({k: dict(source=c['source'], defines=list(c['defines'])) if 'source' in c
                                   else derive(default[c['base']], c) for k, c in i4['new'].items()})
        table['markers'].update(i4.get('markers', {}))
    if a.profile != 'generic':
        apply_profile(table, profile_changes(a.arch, a.profile))
    for entry in table['pipelines'].values():
        # Stream the multi-head expansion without changing its quantization.
        # Leave qualified Wide and experimental width overrides untouched.
        if (a.arch == 'rdna3' and a.profile == 'z1-extreme-turbo' and not a.ultra_f16_widths
                and not a.small_ultra_speed and not a.ultra_wide_speed and not a.legacy_int4):
            if entry['source'] == 'fswin_t.comp' and any(f'NR_C={w}' in entry['defines'] for w in (64,128,256)):
                entry['defines'].append('NR_MLP_STREAM=1')
            if entry['source'] == 'vit_attn.comp':
                entry['defines'].append('NR_BOUNDED_PROB=1')
        if a.small_ultra_speed == 'stream' and entry['source'] == 'fswin_t.comp':
            d = entry['defines']
            if 'NR_PERSIST=1' in d and ('NR_PERSIST_DS=1' in d or 'NR_PERSIST_UPS=1' in d):
                entry['defines'] = [x for x in d if not x.startswith('NR_WAVE_UNIFORM=')]
                entry['defines'] += ['NR_MLP_STREAM=1', 'NR_WAVE_UNIFORM=1']
        if entry['source'] == 'fswin_t.comp' and any(f'NR_C={w}' in entry['defines'] for w in a.ultra_f16_widths):
            entry['defines'] = [d for d in entry['defines'] if not d.startswith('NR_QUANT_F16_ONLY=')]
            entry['defines'].append('NR_QUANT_F16_ONLY=1')
        if entry['source'] == 'fswin_t.comp' and a.ultra_mlp_divisor != 1 and any(f'NR_C={w}' in entry['defines'] for w in (64,128,256)):
            entry['defines'] = [d for d in entry['defines'] if not d.startswith('NR_MLP_DIVISOR=')]
            entry['defines'].append(f'NR_MLP_DIVISOR={a.ultra_mlp_divisor}')
            if a.ultra_mlp_divisor == 8 and 'NR_SWI4=1' not in entry['defines']:
                entry['defines'] = [d for d in entry['defines'] if not d.startswith('NR_EXPAND_GROUP=')]
                entry['defines'].append('NR_EXPAND_GROUP=2')
        if (a.ultra_wide_speed in ('compact', 'stripe', 'mixed') and entry['source'] == 'attn.comp'
                and 'NR_ATTN_I4=1' in entry['defines']):
            # Use the general QKV path with boundary checks in the epilogue
            # instead of duplicating projections. Keep constant-head softmax.
            entry['defines'] = [d for d in entry['defines'] if not d.startswith('NR_ATTN_EDGE=')]
            entry['defines'].append('NR_ATTN_EDGE=0')
        if a.ultra_wide_speed and entry['source'] == 'fswin_t.comp' and any(f'NR_C={w}' in entry['defines'] for w in (64,128,256)):
            entry['defines'].append('NR_MLP_STREAM=1')
            # These persistent kernels use one 32-lane subgroup per wave.
            # Share its ID across lanes without changing any matrix operations.
            if (a.ultra_wide_speed in ('uniform', 'compact', 'stripe', 'mixed') and 'NR_PERSIST=1' in entry['defines']
                    and ('NR_PERSIST_UPS=1' in entry['defines'] or 'NR_PERSIST_DS=1' in entry['defines'])
                    and 'NR_C=64' not in entry['defines']):
                entry['defines'] = [d for d in entry['defines'] if not d.startswith('NR_WAVE_UNIFORM=')]
                entry['defines'].append('NR_WAVE_UNIFORM=1')
                d = entry['defines']
                if a.ultra_wide_speed == 'mixed' and 'NR_C=256' in d:
                    entry['defines'] = [x for x in d if not x.startswith('NR_EXPAND_GROUP=')]
                    entry['defines'].append('NR_EXPAND_GROUP=2')
                if ((a.ultra_wide_speed == 'stripe' and 'NR_C=256' in d)
                        or (a.ultra_wide_speed in ('stripe', 'mixed') and 'NR_C=128' in d and 'NR_PERSIST_UPS=1' in d)):
                    entry['defines'].append('NR_LDS_STRIPE=1')
            if a.ultra_wide_speed == 'budget' and 'NR_C=64' in entry['defines'] and 'NR_PERSIST_UPS=1' in entry['defines']:
                entry['defines'] = [d for d in entry['defines'] if not d.startswith('NR_EXPAND_GROUP=')]
                entry['defines'] += ['NR_EXPAND_GROUP=2', 'NR_MLP_DIVISOR=4']
    suffix = '' if a.profile == 'generic' else '-' + a.profile
    if a.ultra_f16_widths:
        suffix += '-f16-' + '-'.join(map(str, sorted(set(a.ultra_f16_widths))))
    if a.ultra_mlp_divisor != 1:
        suffix += f'-mlp-div{a.ultra_mlp_divisor}'
    if a.small_ultra_speed:
        suffix += '-small-speed-' + a.small_ultra_speed
    elif a.ultra_wide_speed:
        suffix += '-wide-speed-' + a.ultra_wide_speed
    out = a.out or R / 'build/linux' / a.arch / ((f'network-{overlay}' if overlay else 'network') + suffix)
    if out.exists():
        shutil.rmtree(out)
    (out / 'runtime').mkdir(parents=True)
    (out / 'temporal').mkdir()

    pipelines = table['pipelines']
    # post_no_out1 in the manifest tells the host that the post kernels never write their second output (it makes
    # that image 1x1): it has to say what they are built with.
    consts = dict(r.split() for r in table['markers']['shader-constants.txt'][1:])
    if consts.get('post_no_out1') == '1' and 'NR_POST_NO_OUT1=1' not in pipelines['fswinimagepost32']['defines']:
        sys.exit('pipelines.json: post_no_out1 1, but fswinimagepost32 is built without NR_POST_NO_OUT1=1')
    for name, e in pipelines.items():
        glslang(a.arch, R / 'linux/shaders' / a.arch / e['source'], e['defines'], out / f'g_{name}.spv')
    for name, text in table['markers'].items():
        (out / name).write_text('\n'.join(text) + '\n' if isinstance(text, list) else text + '\n')
    if a.profile != 'generic':
        (out / 'gpu-profile.txt').write_text(a.profile + '\n')
    if a.ultra_mlp_divisor != 1:
        (out / 'speed-candidate.json').write_text(json.dumps({
            'network': 'CC_SILVER_AARDWOLD_OPTIMIZED-ultra', 'approximate': True,
            'mlp_divisor': a.ultra_mlp_divisor, 'widths': [64,128,256],
            'weight_layout': 'unchanged', 'f16_widths': sorted(set(a.ultra_f16_widths))}, indent=2) + '\n')
    if a.ultra_wide_speed or a.small_ultra_speed:
        (out / 'wide-speed.json').write_text(json.dumps({
            'network': a.network or 'CC_SILVER_AARDWOLD_OPTIMIZED-ultra',
            'reference': 'Small Ultra Turbo' if a.small_ultra_speed else 'Silver Ultra Wide',
            'approximate_relative_to_reference': a.small_ultra_speed == 'wide' or a.ultra_wide_speed == 'budget',
            'mode': a.small_ultra_speed or a.ultra_wide_speed, 'mlp_stream': True, 'weight_layout': 'unchanged',
            'hidden_fragments_kept': 'C64 persistent decoder: 2/8; all others: all' if a.ultra_wide_speed == 'budget' else 'all',
            'f16_widths': sorted(set(a.ultra_f16_widths))}, indent=2) + '\n')
    for name, v in table['variants'].items():
        base = pipelines[v['base']]
        glslang(a.arch, R / 'linux/shaders' / a.arch / base['source'], base['defines'] + v['add'],
                out / 'temporal' / f'{name}.spv')
    # RDNA3 omits Style grade; acceleration exists only where the manifest provides it.
    grade = table.get('style_grade', {'pipelines': [], 'variants': [], 'add': []})
    grades = [('_grade', grade['add'])]
    if 'accel_add' in grade:
        grades.append(('_grade_accel', grade['accel_add']))
    for suffix, add in grades:
        for name in grade['pipelines']:
            e = pipelines[name]
            glslang(a.arch, R / 'linux/shaders' / a.arch / e['source'], e['defines'] + add, out / f'g_{name}{suffix}.spv')
        for name in grade['variants']:
            base = pipelines[table['variants'][name]['base']]
            glslang(a.arch, R / 'linux/shaders' / a.arch / base['source'],
                    base['defines'] + table['variants'][name]['add'] + add, out / 'temporal' / f'{name}{suffix}.spv')
    for k in MOTION:
        glslang(a.arch, R / 'linux/shaders/passes' / f'{k}.comp', [], out / 'temporal' / f'{k}.spv')
    shutil.copy2(out / 'shader-constants.txt', out / 'temporal' / 'shader-constants.txt')
    if a.legacy_int4 or a.int4 or a.performance or a.ultra or a.network in SILVER_AARDWOLD_INT4 or overlay == 'CC_SMALL_FP8_OPTIMIZED-ultra':
        for name in i4['iu4']:
            (out / f'g_{name}.spv.iu4').write_text('0\n')
    if a.int4 or a.performance or a.ultra or a.network in SILVER_AARDWOLD_INT4:
        hs = sorted(k for k, e in pipelines.items() if 'NR_ACT_HS=2' in e['defines'])
        (out / 'hs-pipelines.txt').write_text('\n'.join(hs) + '\n')
    if overlay:
        fixp = sorted(k for k, e in pipelines.items() if 'NR_FIXP=1' in e['defines'])
        (out / 'fixed-attention.txt').write_text('\n'.join(fixp) + '\n')
        consth = sorted(k for k, e in pipelines.items() if 'NR_CONSTH=1' in e['defines'])
        if consth:
            (out / 'const-heads.txt').write_text('\n'.join(consth) + '\n')
        # the pipelines with the int4 QKV products: the host runs them only on layers that have the tables (nr_graph.cpp)
        q4 = sorted(k for k, e in pipelines.items() if 'NR_SWQ4=1' in e['defines'])
        if q4:
            (out / 'int4-qkv.txt').write_text('\n'.join(q4) + '\n')
        if i4.get('routes'):
            lines = []
            for r in i4['routes']:
                assert all(f'{k}{r["suffix"]}' in pipelines for k in r['kernels']), r
                lines.append(' '.join([r['suffix']] + r['kernels'] + [':'] + [str(b) for b in r['blocks']]))
            (out / 'block-routes.txt').write_text('\n'.join(lines) + '\n')
        (out / 'runtime').rmdir()
    else:
        runtime = [k for k in RUNTIME if not k.startswith('runtime_reuse_')] + ['runtime_seamless', 'runtime_seamless_pair', 'runtime_flow_lite', 'runtime_network_history'] if a.arch == 'rdna3' else RUNTIME
        if a.arch == 'rdna3':
            glslang(a.arch, R / 'linux/shaders/passes/runtime_seamless.comp',
                    ['NR_TEMPORAL_PAIR=1', 'NR_FUSED_HISTORY=1'], out / 'runtime/runtime_seamless_fused.spv')
            glslang(a.arch, R / 'linux/shaders/passes/runtime_network_history.comp', ['NR_NETWORK_FAST=1'],
                    out / 'runtime/runtime_network_history_fast.spv')
        for k in runtime:
            source = 'runtime_seamless' if k == 'runtime_seamless_pair' else k
            defines = ['NR_TEMPORAL_PAIR=1'] if k == 'runtime_seamless_pair' else []
            glslang(a.arch, R / 'linux/shaders/passes' / f'{source}.comp', defines, out / 'runtime' / f'{k}.spv')
    run_queued()
    if a.arch == 'rdna3':
        (out / 'temporal' / 'network-history-v1.txt').write_text('2: projected RGB + confidence\n')
    print(f'{out}: {len(pipelines) + len(grade["pipelines"])} network pipelines, '
          f'{len(table["variants"]) + len(grade["variants"]) + len(MOTION)} temporal, '
          f'{0 if overlay else len(runtime)} runtime')

    if a.check:
        bad = [p.name for p in sorted(out.iterdir()) if p.is_file()
               if not (a.check / p.name).is_file() or (a.check / p.name).read_bytes() != p.read_bytes()]
        print('check against', a.check, ':', 'identical' if not bad else 'DIFFERENT: ' + ' '.join(bad))
        sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
