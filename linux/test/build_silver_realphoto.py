#!/usr/bin/env python3
"""Private Silver Ultra experiment: replace elements changed by a Small model.

Inputs are normal original Small, trained normal Small, original Silver and
official Silver Optimized packs. Outputs stay outside Git. No game files,
runtime code or shader definitions are changed.
"""
import argparse
import bisect
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "linux/package/model-tools"))
import import_small_model as model
import small_int4

SILVER = "CC_SILVER_AARDWOLD"
OPTIMIZED = SILVER + "_OPTIMIZED"
BLOCK_MAP = {0: 0, 1: 1, 2: 4, 3: 5, 4: 8, 5: 9, 6: 14, 7: 15, 8: 22,
             9: 23, 10: 30, **{i: i + 20 for i in range(11, 20)},
             20: 41, 21: 47, 22: 48, 23: 55, 24: 56, 25: 61,
             26: 62, 27: 65, 28: 66, 29: 69, 30: 70}


class Pack:
    def __init__(self, path):
        self.path = path.resolve()
        self.data = self.path.read_bytes()
        if self.data[:8] != b"NRMODEL1":
            raise ValueError(f"not a model pack: {path}")
        count, reserved = struct.unpack_from("<II", self.data, 8)
        if reserved or not 0 < count < 4096:
            raise ValueError("invalid model index")
        self.index, at = {}, 16
        for _ in range(count):
            n, = struct.unpack_from("<I", self.data, at)
            at += 4
            if not 0 < n <= 4096 or at + n + 16 > len(self.data):
                raise ValueError("invalid model entry")
            name = self.data[at:at + n].decode()
            at += n
            offset, size = struct.unpack_from("<QQ", self.data, at)
            at += 16
            if name in self.index or offset + size > len(self.data):
                raise ValueError("duplicate or truncated model entry")
            self.index[name] = offset, size
        end = at
        for offset, size in sorted(self.index.values()):
            if offset < end:
                raise ValueError("overlapping model data")
            end = offset + size
        if end != len(self.data):
            raise ValueError("trailing model data")

    def get(self, name, data=None):
        offset, size = self.index[name]
        return (self.data if data is None else data)[offset:offset + size]

    def put(self, name, value, data):
        offset, size = self.index[name]
        if len(value) != size:
            raise ValueError(f"wrong replacement size: {name}")
        data[offset:offset + size] = value


def target_name(name):
    match = re.search(r"block(\d+)\.layer", name)
    if not match:
        raise ValueError(f"not a block weight: {name}")
    return name[:match.start(1)] + str(BLOCK_MAP[int(match[1])]) + name[match.end(1):]


def storage_ranges(name, size, matrices, floats):
    if name in floats:
        return [(0, size, struct.calcsize(floats[name]))]
    # Raw ViT QKV starts with FP32 normalization scales. Other uncovered
    # scalar storage is half-word based, including unused padding.
    default = 4 if name.startswith("inventory/") and matrices.get(name, [(0, 0)])[0][0] == 128 else 2
    ranges, at = [], 0
    for start, length in sorted(matrices.get(name, [])):
        if start > at:
            ranges.append((at, start, default))
        ranges.append((start, start + length, 1))
        at = start + length
    if at < size:
        ranges.append((at, size, default))
    return ranges


def replace_changed(original, trained, destination, ranges):
    if len(original) != len(trained) or len(original) != len(destination):
        raise ValueError("shape mismatch")
    out = bytearray(destination)
    changed = {1: 0, 2: 0, 4: 0}
    for start, end, width in ranges:
        if (end - start) % width:
            raise ValueError("unaligned numerical element")
        if width == 1:
            for i in range(start, end):
                if original[i] != trained[i]:
                    out[i] = trained[i]
                    changed[1] += 1
        else:
            for i in range(start, end, width):
                if original[i:i + width] != trained[i:i + width]:
                    out[i:i + width] = trained[i:i + width]
                    changed[width] += 1
    return bytes(out), changed


def e4_decode(code):
    sign = -1.0 if code & 128 else 1.0
    exponent, mantissa = code >> 3 & 15, code & 7
    if exponent == 15 and mantissa == 7:
        raise ValueError("non-finite FP8 parameter")
    return sign * (mantissa * 2 ** -9 if exponent == 0 else (1 + mantissa / 8) * 2 ** (exponent - 7))


E4_POSITIVE = [e4_decode(i) for i in range(127)]


def e4_encode(value):
    if not math.isfinite(value):
        raise ValueError("non-finite derived FP8 parameter")
    sign = 128 if math.copysign(1.0, value) < 0 else 0
    absolute = min(abs(value), 448.0)
    at = bisect.bisect_left(E4_POSITIVE, absolute)
    if at and (at == len(E4_POSITIVE) or absolute - E4_POSITIVE[at - 1] < E4_POSITIVE[at] - absolute
               or (absolute - E4_POSITIVE[at - 1] == E4_POSITIVE[at] - absolute and (at - 1) % 2 == 0)):
        at -= 1
    return sign | at


def merged_qkv(qkv, projection):
    if len(qkv) != 96 * 32 or len(projection) != 32 * 32:
        raise ValueError("merged attention requires one 32-channel head")
    values = [e4_decode(v) for v in qkv[64 * 32:]]
    output = [e4_decode(v) for v in projection]
    result = bytearray(qkv)
    for n in range(32):
        for k in range(32):
            # This is a new experiment, not a claim of equivalence across
            # the intermediate rounding removed by the optimized network.
            result[(64 + n) * 32 + k] = e4_encode(sum(output[n * 32 + j] * values[j * 32 + k]
                                                         for j in range(32)))
    return bytes(result)


def bias_storage_index(i, j):
    lane = 4 * ((i % 16) % 8) + ((j % 16) % 8) // 2
    slot = (j % 2) | (((i % 16) // 8) << 1) | (((j % 16) // 8) << 2)
    return (4 * (i // 16) + j // 16) * 256 + lane * 8 + slot


def fixed_bias(raw):
    if len(raw) != 8192:
        raise ValueError("fixed attention requires a 64x64 FP16 bias")
    values = struct.unpack("<4096e", raw)
    encoded = [0.0] * 4096
    for query in range(64):
        logits = [values[bias_storage_index(query, key)] for key in range(64)]
        maximum = max(logits)
        exp = [math.exp(value - maximum) for value in logits]
        total = sum(exp)
        for key, value in enumerate(exp):
            # nr_graph.cpp bakes this affine before the fixed FP8 table.
            encoded[bias_storage_index(query, key)] = (value / total - 1.30078125) / 0.044921875
    return struct.pack("<4096e", *encoded)


def verify_reference(pack, name):
    sums = ROOT / f"linux/package/model-tools/model-files-{name}.sha256"
    expected = {}
    for line in sums.read_text().splitlines():
        if line.strip():
            digest, key = line.split(None, 1)
            expected[key.strip()] = digest
    if expected.keys() != pack.index.keys():
        raise ValueError(f"wrong original {name} entries")
    for key, digest in expected.items():
        if hashlib.sha256(pack.get(key)).hexdigest() != digest:
            raise ValueError(f"not the unchanged {name}: {key}")


def native_tables(root):
    paths, shapes = {}, {}
    for folder in ("vit", "swin"):
        for path in sorted((root / folder).glob("*.fix.bin")):
            data = path.read_bytes()
            if len(data) < 24:
                raise ValueError(f"truncated correction table: {path}")
            magic, n, k, rotation, escapes, _ = struct.unpack_from("<6I", data)
            if magic != 0x58463449 or not n or not k or k % 2 or len(data) != 24 + n + (n * k + 3) // 4 + escapes * 8:
                raise ValueError(f"invalid correction table: {path}")
            name = path.name[:-len(".fix.bin")]
            if name in paths:
                raise ValueError(f"duplicate correction table: {name}")
            paths[name] = path.relative_to(root)
            shapes[name] = {"n": n, "k": k, "rotation": rotation}
    return paths, shapes


def rtn_selected(source, destination, names):
    shutil.copytree(source, destination)
    paths, shapes = native_tables(destination)
    for name in names:
        path = destination / paths[name]
        header = list(struct.unpack_from("<6I", path.read_bytes()))
        header[4] = 0
        n, k = shapes[name]["n"], shapes[name]["k"]
        path.write_bytes(struct.pack("<6I", *header) + bytes(n + (n * k + 3) // 4))
        mu = path.with_name(name + ".mu.bin")
        if mu.stat().st_size not in (k * 8, k * 8 + n * 4):
            raise ValueError(f"unexpected calibration means: {mu}")
        mu.write_bytes(mu.read_bytes()[:k * 8])


def run_native(tool, weights, data, output, log):
    print(f"Generating {output.name} on CPU ...", flush=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("NR_", "DLSSNR_"))}
    result = subprocess.run([str(tool), "--network", OPTIMIZED, str(weights), str(data), str(output)],
                            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    log.write_text(result.stdout)
    if result.returncode:
        raise ValueError(f"native decoder failed:\n{result.stdout[-4000:]}")


def int4_payloads(path):
    data = path.read_bytes()
    count, = struct.unpack_from("<I", data, 8)
    result, at = {}, 20
    for _ in range(count):
        length, = struct.unpack_from("<I", data, at)
        at += 4
        name = data[at:at + length].decode()
        at += length
        n, k, key = struct.unpack_from("<IIQ", data, at)
        at += 16
        end = at + n * k // 2 + n * 8
        result[name] = key, data[at:end]
        at = end
    return result


def build(args):
    output = args.output.expanduser().absolute()
    if output.exists() or output.is_symlink():
        raise ValueError(f"output already exists: {output}")
    small, trained = Pack(args.small_original), Pack(args.realphoto)
    silver, optimized = Pack(args.silver_original), Pack(args.silver_optimized)
    verify_reference(small, "CC_SMALL_FP8")
    verify_reference(silver, SILVER)
    fitted_sha = model.read_checksum(ROOT / f"linux/data/{OPTIMIZED}/{OPTIMIZED}.bin.sha256")
    if model.digest(optimized.data) != fitted_sha:
        raise ValueError("Silver Optimized reference does not match its official checksum")
    _, small_sizes, matrices, floats = model.schema()
    model.parse_pack(trained.data, small_sizes)
    model.validate_values(trained.data, trained.index, matrices, floats)
    raw_data, opt_data = bytearray(silver.data), bytearray(optimized.data)
    report = {"experiment": "direct changed-element RealPhoto/Small -> Silver Ultra", "block_map": BLOCK_MAP,
              "gpu_validation": "not run", "inputs": {label: {"path": str(p.path), "sha256": model.digest(p.data)}
                  for label, p in [("small_original", small), ("realphoto", trained), ("silver_original", silver),
                                   ("silver_optimized", optimized)]}, "transplants": [], "derived_attention": []}
    mapped, changed_blocks, matrix_views, float_views = set(), set(), {}, {}
    for source, size in small_sizes.items():
        target = target_name(source)
        if target in mapped or silver.index[target][1] != size or optimized.index[target][1] != size:
            raise ValueError(f"invalid transplant mapping: {source} -> {target}")
        mapped.add(target)
        ranges = storage_ranges(source, size, matrices, floats)
        before, after = small.get(source), trained.get(source)
        if before == after:
            continue
        value, counts = replace_changed(before, after, silver.get(target), ranges)
        silver.put(target, value, raw_data)
        aliases = [target] + (["performance/" + target] if "performance/" + target in optimized.index else [])
        for alias in aliases:
            value, _ = replace_changed(before, after, optimized.get(alias), ranges)
            optimized.put(alias, value, opt_data)
            if source in matrices:
                matrix_views[alias] = matrices[source]
            if source in floats:
                float_views[alias] = floats[source]
        changed_blocks.add(int(re.search(r"block(\d+)", target)[1]))
        report["transplants"].append({"source": source, "target": target, "optimized_targets": aliases,
                                      "bytes": size, "changed_storage_elements_by_width": counts})
    # Full-attention source parameters have a different meaning from the
    # optimized merged-V and fixed-probability fields. Convert their representation.
    for block in (66, 69, 70):
        if block not in changed_blocks:
            continue
        folder = "unpacked-postblock" if block == 70 else "unpacked"
        base = f"{folder}/block{block}.layer0.layer"
        qkv, projection = base + ".qkv.bin", base + ".attn_out_proj.bin"
        merged = merged_qkv(silver.get(qkv, raw_data), silver.get(projection, raw_data))
        original = bytearray(optimized.get(qkv, opt_data))
        original[64 * 32:] = merged[64 * 32:]
        optimized.put(qkv, original, opt_data)
        report["derived_attention"].append({"block": block, "operation": "V <- O @ V, FP8; transplanted Q/K rows retained"})
        if block in (66, 70):
            bias = base + ".attn_pos_bias.bin"
            optimized.put(bias, fixed_bias(silver.get(bias, raw_data)), opt_data)
            report["derived_attention"].append({"block": block, "operation": "bias-only softmax -> encoded fixed probability table"})
    for block in (0, 1, 4):
        if block in changed_blocks:
            folder = "unpacked-preblock" if block == 0 else "unpacked"
            bias = f"{folder}/block{block}.layer0.layer.attn_pos_bias.bin"
            optimized.put("performance/" + bias, fixed_bias(silver.get(bias, raw_data)), opt_data)
            report["derived_attention"].append({"block": block, "variant": "performance", "operation": "bias-only softmax -> encoded fixed probability table"})
    model.validate_values(opt_data, optimized.index, matrix_views, float_views)
    report["unchanged_silver_layers"] = "Additional Silver layers retain stock parameters; see the explicit block map."
    report["limitations"] = ["No fine-tuning or activation calibration.", "Silver Ultra optimized activations remain unchanged.",
                             "Fixed attention discards dynamic Q/K operations; derived tables use only updated positional bias.",
                             "Small 22/26/28 map to Silver 48/62/66 despite different shifted-window context."]
    root = args.int4_package.resolve() / "int4"
    tool = root / "dlssnr-int4-weights"
    tables = root / "dlssnr-amd" / (OPTIMIZED + "-ultra")
    if not tool.is_file() or not tables.is_dir():
        raise ValueError("missing native Silver Ultra package")
    _, shapes = native_tables(tables)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".silver-realphoto-", dir=output.parent) as tmp:
        stage = Path(tmp)
        (stage / "logs").mkdir()
        (stage / (SILVER + ".bin")).write_bytes(raw_data)
        opt_path = stage / (OPTIMIZED + ".bin")
        opt_path.write_bytes(opt_data)
        with tempfile.TemporaryDirectory(prefix="native-", dir=stage) as work:
            work = Path(work)
            reference, probe = work / "stock-int4.bin", work / "probe-int4.bin"
            reference_opt = work / "stock-optimized.bin"
            reference_opt.write_bytes(optimized.data)
            run_native(tool, reference_opt, tables, reference, stage / "logs/stock-int4.log")
            reference_info = small_int4.validate_pack(reference, shapes)
            if reference_info["sha256"] != model.read_checksum(root / (OPTIMIZED + "_INT4.bin.sha256")):
                raise ValueError("native stock Silver INT4 checksum differs from reference")
            run_native(tool, opt_path, tables, probe, stage / "logs/probe-int4.log")
            probe_info = small_int4.validate_pack(probe, shapes)
            changed = [name for name in shapes if reference_info["matrices"][name]["model_key"]
                       != probe_info["matrices"][name]["model_key"]]
            custom_tables = work / "tables"
            rtn_selected(tables, custom_tables, changed)
            int4_path = stage / (OPTIMIZED + "_INT4.bin")
            run_native(tool, opt_path, custom_tables, int4_path, stage / "logs/final-int4.log")
            final = small_int4.validate_pack(int4_path, shapes)
            for name in shapes:
                if final["matrices"][name]["model_key"] != probe_info["matrices"][name]["model_key"]:
                    raise ValueError(f"INT4 runtime key changed unexpectedly: {name}")
            reference_payload, final_payload = int4_payloads(reference), int4_payloads(int4_path)
            for name in shapes.keys() - set(changed):
                if reference_payload[name] != final_payload[name]:
                    raise ValueError(f"unchanged stock INT4 matrix differs: {name}")
            final.update(mode="selective_custom_rtn", rtn_matrices=changed,
                         original_gptq_matrices=sorted(shapes.keys() - set(changed)),
                         stock_reference_sha256=reference_info["sha256"],
                         source_optimized_sha256=model.digest(opt_data))
            report["int4"] = final
        report["outputs"] = {p.name: {"bytes": p.stat().st_size, "sha256": small_int4.sha256(p)}
                             for p in stage.glob("*.bin")}
        report["mapped_source_entries"] = len(mapped)
        report["changed_source_entries"] = len(report["transplants"])
        report["silver_base_entries"] = len(silver.index)
        report["silver_optimized_entries"] = len(optimized.index)
        (stage / "experiment-report.json").write_text(json.dumps(report, indent=2) + "\n")
        if output.exists() or output.is_symlink():
            raise ValueError("output appeared during generation")
        stage.rename(output)
    print(json.dumps({"output": str(output), "changed_source_entries": report["changed_source_entries"],
                      "outputs": report["outputs"], "rtn_matrices": len(report["int4"]["rtn_matrices"]),
                      "stock_gptq_matrices": len(report["int4"]["original_gptq_matrices"])}, indent=2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("small-original", "realphoto", "silver-original", "silver-optimized", "int4-package", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    args = parser.parse_args()
    try:
        build(args)
    except (OSError, ValueError, KeyError, struct.error) as exc:
        parser.exit(1, f"Error: {exc}\n")


if __name__ == "__main__":
    main()
