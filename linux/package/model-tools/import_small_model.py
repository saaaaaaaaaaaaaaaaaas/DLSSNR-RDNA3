#!/usr/bin/env python3
"""Import custom FP8 small-model weights into this project's model containers.

    import_small_model.py INPUT --reference-small ORIGINAL --output NEW_DIRECTORY
    import_small_model.py INPUT --small-only --output NEW_DIRECTORY

INPUT is a raw WEIGHTS_CC_SMALL_FP8 resource, an existing normal NRMODEL1 pack,
or a directory containing resource variants. By default, produce the normal
model plus OPTIMIZED and legacy EXPERIMENTAL hybrids. The hybrids combine
custom entries with verified stock fitted entries; they are not recalibrated
custom networks. OPTIMIZED includes performance/ and performance-sink/ entries.
--int4 additionally creates both Ultra INT4 packs using a native CPU backend.
Custom models use RTN with the runtime's stock activation quantizers.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True

from inspect_nr import FormatError, parse_weights
import unpack_postblock
import unpack_preblock
import unpack_splitswin
import unpack_swin_family
import unpack_vit
import small_int4


HERE = Path(__file__).resolve().parent
SMALL = "CC_SMALL_FP8.bin"
OPTIMIZED = "CC_SMALL_FP8_OPTIMIZED.bin"
EXPERIMENTAL = "CC_SMALL_FP8_EXPERIMENTAL.bin"
STOCK_SHA256 = "7e966e2639dbec6596aa0bac3b8761137d2c40ca8cb4aca30df7ca10043c6e33"
MAX_INPUT_BYTES = 512 * 1024 * 1024
PERFORMANCE_PREFIXES = ("performance", "performance-sink")
VARIANTS = {
    "optimized": (OPTIMIZED, "CC_SMALL_FP8_OPTIMIZED", "CC_SMALL_FP8_OPTIMIZED.delta",
                  ("CC_SMALL_FP8_OPTIMIZED.bin.sha256",)),
    "experimental": (EXPERIMENTAL, "experimental", "dlssnr-small-experimental.delta",
                     ("dlssnr-small-experimental.sha256", EXPERIMENTAL + ".sha256")),
}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read_checksum(path):
    fields = path.read_text().split()
    if not fields or len(fields[0]) != 64 or any(c not in "0123456789abcdefABCDEF" for c in fields[0]):
        raise FormatError(f"invalid SHA-256 file: {path}")
    return fields[0].lower()


def schema():
    """Derive sizes from the same region maps that the runtime's unpackers use."""
    graph = json.loads((HERE / "descriptor-CC_SMALL_FP8.json").read_text())
    raw, packed, matrices, floats = {}, {}, {}, {}

    def add(folder, base, name, size, kind):
        key = f"{folder}/{base}.{name}.bin"
        packed[key] = size
        if kind == "matrix":
            matrices[key] = [(0, size)]
        elif kind in ("fp16", "f32"):
            floats[key] = "<e" if kind == "fp16" else "<f"

    for block in graph["blocks"]:
        for layer in block["layers"]:
            base = f"block{block['index']}.layer{layer['index']}.layer"
            family = layer["type"]
            source_matrices = []
            if family.startswith("CCTinlayoutFused"):
                if "PreBlock" in family:
                    folder, regions = "unpacked-preblock", unpack_preblock.REGIONS
                elif "PostBlock" in family:
                    folder, regions = "unpacked-postblock", unpack_postblock.REGIONS
                else:
                    ci, co = layer["input_channels"], layer["output_channels"]
                    c = min(ci, co)
                    folder = "unpacked"
                    regions = unpack_swin_family.regions(c, c // 32, ci, co)
                raw[base] = regions[-1][2]
                for name, start, end, *_, kind in regions:
                    add(folder, base, name, end - start, kind)
                    if kind == "matrix":
                        source_matrices.append((start, end - start))
            elif family in unpack_splitswin.LAYOUT:
                end = 0
                for name, kind, offset, a, b in unpack_splitswin.LAYOUT[family]:
                    size = a * b if kind == "matrix" else a * (2 if kind == "fp16" else 1)
                    end = max(end, offset + size)
                    add("unpacked-splitswin", base, name, size, kind)
                    if kind == "matrix":
                        source_matrices.append((offset, size))
                raw[base] = end
            elif family in unpack_vit.LAYOUT:
                n, k, head, tail, split = unpack_vit.LAYOUT[family]
                # FFN expand has the original unused 16-byte trailer.
                raw[base] = head + n * k + 2 * tail + (16 if family == "CCVit1DFfnExpand" else 0)
                source_matrices.append((head, n * k))
                if head:
                    add("unpacked-vit", base, "header", head, "raw")
                for name in (["q", "k", "v"] if split == 3 else ["weight"]):
                    add("unpacked-vit", base, name, n * k // split, "matrix")
                if tail:
                    add("unpacked-vit", base, "skip_weight", 2 * tail, "fp16")
            elif family == "CCVit1DAttention":
                raw[base] = 2
            else:
                raise FormatError(f"unsupported descriptor family: {family}")
            key = f"inventory/weights/{base}.bin"
            packed[key] = raw[base]
            matrices[key] = source_matrices
    raw["block30.layer0.blend_scale"] = 2
    names = [line.strip() for line in (HERE / "model-files-CC_SMALL_FP8.txt").read_text().splitlines()
             if line.strip() and not line.startswith("#")]
    return raw, {n: packed[n] for n in names}, {n: matrices[n] for n in names if n in matrices}, {
        n: fmt for n, fmt in floats.items() if n in names}


def read_input(path):
    if not path.is_file():
        raise FormatError(f"not a regular input file: {path}")
    if path.stat().st_size > MAX_INPUT_BYTES:
        raise FormatError(f"input exceeds {MAX_INPUT_BYTES // 2**20} MiB: {path}")
    return path.read_bytes()


def validate_resource(data, expected):
    records = parse_weights(data)
    actual = {r["name"]: r for r in records}
    if actual.keys() != expected.keys():
        missing, extra = sorted(expected.keys() - actual.keys()), sorted(actual.keys() - expected.keys())
        raise FormatError(f"not the supported small-model resource (missing {missing[:3]}, extra {extra[:3]})")
    for name, size in expected.items():
        r = actual[name]
        if r["payload_size"] != size:
            raise FormatError(f"{name}: {r['payload_size']} bytes, expected FP8 layout's {size}; "
                              "FP16 and INT8 replacement-DLL layouts are not supported; use the FP8 variant")
        if (r["type_id"], r["layout_id"], r["device_id"], r["storage_shape"]) != (0, 0, 1, [size // 2]):
            raise FormatError(f"{name}: unsupported resource metadata")
    return records


def parse_pack(data, expected, require_alignment=True):
    if len(data) < 16 or data[:8] != b"NRMODEL1":
        raise FormatError("not an NRMODEL1 model pack")
    count, reserved = struct.unpack_from("<II", data, 8)
    if reserved or count != len(expected):
        raise FormatError(f"unexpected model pack ({count} entries, expected {len(expected)})")
    index, at = {}, 16
    for _ in range(count):
        if at + 4 > len(data):
            raise FormatError("truncated model index")
        n, = struct.unpack_from("<I", data, at)
        at += 4
        if not 0 < n <= 4096 or at + n + 16 > len(data):
            raise FormatError("invalid model entry name length")
        try:
            name = data[at:at + n].decode("utf-8")
        except UnicodeDecodeError as exc:
            raise FormatError("invalid model entry name") from exc
        at += n
        off, size = struct.unpack_from("<QQ", data, at)
        at += 16
        if name in index or name not in expected or size != expected[name]:
            raise FormatError(f"unexpected, duplicate or incorrectly sized model entry: {name}")
        if (require_alignment and off % 256) or off + size > len(data):
            raise FormatError(f"invalid model data range: {name}")
        index[name] = off, size
    end = at
    for off, size in sorted(index.values()):
        if off < end:
            raise FormatError("overlapping model entries or index")
        end = off + size
    if end != len(data):
        raise FormatError("trailing model data")
    return index


def validate_values(data, index, matrices, floats):
    for name, ranges in matrices.items():
        off, _ = index[name]
        for start, size in ranges:
            values = data[off + start:off + start + size]
            if b"\x7f" in values or b"\xff" in values:
                raise FormatError(f"non-finite FP8 weight in {name}")
    for name, fmt in floats.items():
        off, size = index[name]
        if any(not math.isfinite(v) for (v,) in struct.iter_unpack(fmt, data[off:off + size])):
            raise FormatError(f"non-finite weight in {name}")


def select_input(path, raw_sizes, pack_sizes):
    """Use layout checks, never the filename's CRC, to choose a folder variant."""
    candidates = sorted(path.glob("*.bin")) if path.is_dir() else [path]
    supported, ignored = [], []
    for candidate in candidates:
        try:
            data = read_input(candidate)
            if data[:8] == b"NRMODEL1":
                parse_pack(data, pack_sizes)
                kind = "NRMODEL1"
            else:
                validate_resource(data, raw_sizes)
                kind = "WEIGHTS_CC_SMALL_FP8_FP8"
            supported.append((candidate, digest(data), kind))
        except (OSError, FormatError, struct.error) as exc:
            if not path.is_dir():
                raise FormatError(f"{candidate}: {exc}") from exc
            ignored.append({"path": str(candidate), "reason": str(exc)})
    if not supported:
        details = "; ".join(f"{Path(i['path']).name}: {i['reason']}" for i in ignored)
        raise FormatError(f"no supported FP8 small model in {path}" + (f" ({details})" if details else ""))
    if len({sha for _, sha, _ in supported}) != 1:
        raise FormatError("multiple different supported models; select a file explicitly: "
                          + ", ".join(str(p) for p, _, _ in supported))
    source, sha, kind = supported[0]
    return source, sha, kind, ignored


def unpack_resource(source, destination, stage, raw_sizes):
    data = read_input(source)
    records = validate_resource(data, raw_sizes)
    with tempfile.TemporaryDirectory(prefix="unpack-", dir=stage) as tmp:
        work = Path(tmp)
        (work / "inventory/weights").mkdir(parents=True)
        (work / "graph").mkdir()
        (work / "inventory/weights_ht.bin").write_bytes(data)
        (work / "inventory/manifest.json").write_text(json.dumps({"weights": records}))
        for r in records:
            # Names have already been checked against the descriptor's exact set.
            (work / "inventory/weights" / (r["name"] + ".bin")).write_bytes(
                data[r["payload_offset"]:r["payload_offset"] + r["payload_size"]])
        shutil.copyfile(HERE / "descriptor-CC_SMALL_FP8.json", work / "graph/descriptor.json")
        commands = [
            ["unpack_swin_family.py", "--artifacts", work, "--output", work / "unpacked", "--max-c", "256"],
            ["unpack_splitswin.py", "--artifacts", work, "--output", work / "unpacked-splitswin"],
            ["unpack_vit.py", "--artifacts", work, "--output", work / "unpacked-vit"],
            ["unpack_preblock.py", work / "inventory/weights/block0.layer0.layer.bin", work / "unpacked-preblock"],
            ["unpack_postblock.py", work / "inventory/weights/block30.layer0.layer.bin", work / "unpacked-postblock"],
            ["pack_model.py", "--root", work, "--list", HERE / "model-files-CC_SMALL_FP8.txt", "--out", destination],
        ]
        (stage / "logs").mkdir()
        for script, *args in commands:
            print(f"Running {script} ...", flush=True)
            result = subprocess.run([sys.executable, str(HERE / script), *map(str, args)],
                                    cwd=work, env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"),
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            (stage / "logs" / (script + ".log")).write_text(result.stdout)
            if result.returncode:
                raise FormatError(f"{script} failed:\n{result.stdout[-4000:]}")


def base_entry(name, expected, allow_variants=False):
    if name in expected:
        return name
    prefix, sep, base = name.partition("/")
    if allow_variants and sep and prefix in PERFORMANCE_PREFIXES and base in expected:
        return base
    raise FormatError(f"unknown fitted entry or unsupported variant: {name}")


def delta_entries(data, expected, allow_variants=False):
    if len(data) < 12 or data[:8] != b"NRXDIFF1":
        raise FormatError("invalid experimental delta")
    count, = struct.unpack_from("<I", data, 8)
    limit = len(expected) * (1 + len(PERFORMANCE_PREFIXES) if allow_variants else 1)
    if not 0 < count <= limit:
        raise FormatError("invalid experimental delta entry count")
    at, result = 12, {}
    for _ in range(count):
        if at + 4 > len(data):
            raise FormatError("truncated experimental delta")
        n, = struct.unpack_from("<I", data, at)
        at += 4
        if not 0 < n <= 4096 or at + n + 8 > len(data):
            raise FormatError("invalid experimental delta entry")
        try:
            name = data[at:at + n].decode("utf-8")
        except UnicodeDecodeError as exc:
            raise FormatError("invalid experimental delta name") from exc
        at += n
        size, = struct.unpack_from("<Q", data, at)
        at += 8
        base = base_entry(name, expected, allow_variants)
        if name in result or size != expected[base] or at + size > len(data):
            raise FormatError(f"invalid experimental replacement: {name}")
        result[name] = data[at:at + size]
        at += size
    if at != len(data):
        raise FormatError("trailing experimental delta data")
    return result


def variant_assets(variant, assets=None):
    _, directory, delta_name, sum_names = VARIANTS[variant]
    if assets is not None:
        root = assets.expanduser().resolve()
        roots = (root / "linux/data", root / "data", root)
    else:
        # Current source checkout, unpacked Linux package, and portable bundle.
        roots = (HERE.parents[1] / "data", HERE.parent)
    for root in roots:
        folder = root / directory
        delta = folder / delta_name
        for name in sum_names:
            sums = folder / name
            if delta.is_file() and sums.is_file():
                return delta, sums
    raise FormatError(f"{variant} delta/checksum not found; keep its data folder next to model-tools "
                      "or use --assets PROJECT_OR_PACKAGE_DIRECTORY")


def replace_entries(data, index, replacements):
    """Retain delta_weights.py's exact index growth and appended-entry layout."""
    pack = bytearray(data)
    added = []
    for name, value in replacements.items():
        if name in index:
            off, size = index[name]
            if len(value) != size:
                raise FormatError(f"incorrect replacement size: {name}")
            pack[off:off + size] = value
        else:
            added.append((name, value))
    if not added:
        return bytes(pack)
    index_end = 16 + sum(20 + len(name.encode()) for name in index)
    grow = sum(20 + len(name.encode()) for name, _ in added)
    header = bytearray(pack[:16])
    struct.pack_into("<I", header, 8, len(index) + len(added))
    for name, (off, size) in index.items():
        encoded = name.encode()
        header += struct.pack("<I", len(encoded)) + encoded + struct.pack("<QQ", off + grow, size)
    end = len(pack) + grow
    for name, value in added:
        encoded = name.encode()
        header += struct.pack("<I", len(encoded)) + encoded + struct.pack("<QQ", end, len(value))
        end += len(value)
    return bytes(header + pack[index_end:] + b"".join(value for _, value in added))


def make_hybrid(custom, reference, expected, delta, fitted_sha256, allow_variants=False):
    if digest(reference) != STOCK_SHA256:
        raise FormatError("--reference-small must be the unchanged stock CC_SMALL_FP8.bin from DLL 310.9.16")
    custom_index, reference_index = parse_pack(custom, expected), parse_pack(reference, expected)
    differences = delta_entries(delta, expected, allow_variants)
    replacements = {}
    for name, difference in differences.items():
        # Variant entries are relative to the original base, even when a delta
        # also replaces that base entry earlier in its stream.
        base = base_entry(name, expected, allow_variants)
        ref_off, size = reference_index[base]
        # Recover actual fitted bytes from their verified base; a bytewise XOR
        # against custom weights is not a numeric or calibrated weight change.
        replacements[name] = (int.from_bytes(reference[ref_off:ref_off + size], "little")
                              ^ int.from_bytes(difference, "little")).to_bytes(size, "little")
    fitted = replace_entries(reference, reference_index, replacements)
    if digest(fitted) != fitted_sha256:
        raise FormatError("fitted assets do not reproduce the stock output checksum")
    return replace_entries(custom, custom_index, replacements), sorted(replacements)


def hybrid_schema(expected, matrices, floats, replacements):
    sizes, matrix_views, float_views = dict(expected), dict(matrices), dict(floats)
    for name in replacements:
        base = base_entry(name, expected, allow_variants=True)
        sizes[name] = expected[base]
        if base in matrices:
            matrix_views[name] = matrices[base]
        if base in floats:
            float_views[name] = floats[base]
    return sizes, matrix_views, float_views


def convert(args):
    raw_sizes, pack_sizes, matrices, floats = schema()
    output = args.output.expanduser().absolute()
    if output.exists() or output.is_symlink():
        raise FormatError(f"output already exists; choose a new directory: {output}")
    source, source_sha, kind, ignored = select_input(args.input.expanduser().resolve(), raw_sizes, pack_sizes)
    print(f"Selected {source} ({kind}).", flush=True)
    variants = [] if args.small_only else (args.variants or list(VARIANTS))
    if args.int4 and "optimized" not in variants:
        raise FormatError("--int4 requires the optimized variant; omit --small-only and include --variants optimized")
    int4_backend = small_int4.find_backend(args.int4_package) if args.int4 else None
    reference, assets = None, {}
    for variant in dict.fromkeys(variants):
        delta_path, sums_path = variant_assets(variant, args.assets)
        delta = read_input(delta_path)
        fitted_sha = read_checksum(sums_path)
        delta_entries(delta, pack_sizes, allow_variants=variant == "optimized")
        assets[variant] = delta, fitted_sha
    if variants:
        if args.reference_small:
            ref_path = args.reference_small.expanduser().resolve()
            if ref_path.is_dir():
                ref_path /= SMALL
            reference = read_input(ref_path)
            if digest(reference) != STOCK_SHA256:
                raise FormatError("--reference-small must be the unchanged stock CC_SMALL_FP8.bin from DLL 310.9.16")
        elif kind == "NRMODEL1" and source_sha == STOCK_SHA256:
            reference = read_input(source)
        else:
            raise FormatError("hybrid outputs require --reference-small ORIGINAL_CC_SMALL_FP8.bin; "
                              "use --small-only to import only the normal model")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".model-import-", dir=output.parent) as tmp:
        stage = Path(tmp)
        normal = stage / SMALL
        if kind == "NRMODEL1":
            shutil.copyfile(source, normal)
        else:
            unpack_resource(source, normal, stage, raw_sizes)
        data = normal.read_bytes()
        index = parse_pack(data, pack_sizes)
        validate_values(data, index, matrices, floats)
        if digest(read_input(source)) != source_sha:
            raise FormatError("input changed during conversion; retry with an unchanged file")
        report = {"schema_version": 2, "source": str(source), "source_sha256": source_sha,
                  "input_format": kind, "ignored_variants": ignored, "gpu_validation": "not run",
                  "outputs": {SMALL: {"sha256": digest(data), "bytes": len(data), "entries": len(index),
                                      "mode": "custom", "stock_sha256": STOCK_SHA256}}}
        for variant, (delta, fitted_sha) in assets.items():
            name = VARIANTS[variant][0]
            hybrid, replaced = make_hybrid(data, reference, pack_sizes, delta, fitted_sha,
                                           allow_variants=variant == "optimized")
            sizes, matrix_views, float_views = hybrid_schema(pack_sizes, matrices, floats, replaced)
            added = [entry for entry in replaced if entry not in pack_sizes]
            hybrid_index = parse_pack(hybrid, sizes, require_alignment=not added)
            validate_values(hybrid, hybrid_index, matrix_views, float_views)
            (stage / name).write_bytes(hybrid)
            preserved = len(index) - (len(replaced) - len(added))
            report["outputs"][name] = {
                "sha256": digest(hybrid), "bytes": len(hybrid), "entries": len(hybrid_index),
                "mode": "hybrid", "variant": variant,
                "reference_sha256": digest(reference), "stock_fitted_sha256": fitted_sha,
                "stock_fitted_entries": replaced, "added_entries": added,
                "custom_entries_preserved": preserved,
                "note": "Stock fitted replacements plus custom remaining entries; not recalibrated for the custom model."}
            if variant == "optimized":
                report["outputs"][name]["ultra_int4_generated"] = False
            print(f"{variant.capitalize()} hybrid: {len(replaced) - len(added)} stock fitted replacements, "
                  f"{len(added)} additions, {preserved} custom entries; image quality is unverified.")
        if args.int4:
            generated = small_int4.generate(stage / OPTIMIZED, int4_backend, stage, assets["optimized"][1])
            report["outputs"].update(generated)
            report["outputs"][OPTIMIZED]["ultra_int4_generated"] = True
        (stage / "import-report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n")
        if output.exists() or output.is_symlink():
            raise FormatError(f"output appeared during conversion: {output}")
        stage.rename(output)
    for name, details in report["outputs"].items():
        print(f"{output / name}\n  SHA-256 {details['sha256']}")
    print(f"Report: {output / 'import-report.json'}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input", type=Path, help="FP8 resource, normal model pack, or folder of .bin variants")
    parser.add_argument("--output", "-o", required=True, type=Path, help="new output directory (never overwritten)")
    parser.add_argument("--reference-small", type=Path, help="unchanged original CC_SMALL_FP8.bin, or its directory")
    parser.add_argument("--assets", type=Path, help="project, Linux data, or unpacked package directory containing fitted assets")
    parser.add_argument("--int4", action="store_true", help="also generate regular and sink Ultra INT4 packs on the CPU")
    parser.add_argument("--int4-package", type=Path, help="Linux package containing the native INT4 tool and Small Ultra tables")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--small-only", action="store_true", help="omit all hybrids and their reference requirement")
    group.add_argument("--variants", nargs="+", choices=VARIANTS,
                       help="hybrids to produce (default: optimized experimental)")
    args = parser.parse_args()
    try:
        convert(args)
    except (OSError, ValueError, struct.error) as exc:
        parser.exit(1, f"Error: {exc}\n")


if __name__ == "__main__":
    main()
