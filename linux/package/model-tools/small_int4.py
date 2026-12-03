#!/usr/bin/env python3
"""CPU-only Small Ultra generation using the project's native decoder."""
import hashlib
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

from inspect_nr import FormatError


NETWORK = "CC_SMALL_FP8_OPTIMIZED"
DATA_DIRECTORY = NETWORK + "-ultra"
OUTPUTS = (NETWORK + "_INT4.bin", NETWORK + "_INT4_SINK.bin")
HERE = Path(__file__).resolve().parent
FNV_OFFSET = 1469598103934665603
FNV_PRIME = 1099511628211


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def checksum(path):
    fields = path.read_text().split()
    if not fields or not re.fullmatch(r"[0-9a-fA-F]{64}", fields[0]):
        raise FormatError(f"invalid SHA-256 file: {path}")
    return fields[0].lower()


def find_backend(package=None):
    root = package.expanduser().resolve() if package is not None else HERE.parent
    for folder in (root / "int4", root):
        tool = folder / "dlssnr-int4-weights"
        for data in (folder / "dlssnr-amd" / DATA_DIRECTORY, folder / DATA_DIRECTORY):
            sums = [folder / (name + ".sha256") for name in OUTPUTS]
            if (tool.is_file() and os.access(tool, os.X_OK) and (data / "settings.txt").is_file()
                    and (data / "shaders").is_dir() and all((data / n).is_dir() for n in ("vit", "vit-sink"))
                    and all(p.is_file() for p in sums)):
                for path in sums:
                    checksum(path)
                return {"tool": tool, "data": data, "checksums": sums}
    raise FormatError("Small Ultra CPU backend not found; use --int4-package /path/to/unpacked-linux-package "
                      "or the portable archive built with INT4 support")


def portable_files(package):
    """Only project decoder/calibration assets, never generated model packs."""
    backend = find_backend(package)
    files = {"int4/dlssnr-int4-weights": backend["tool"]}
    for path in backend["checksums"]:
        files["int4/" + path.name] = path
    for folder in ("vit", "vit-sink"):
        table_shapes(backend["data"] / folder)
    for path in sorted(backend["data"].rglob("*")):
        if path.is_symlink():
            raise FormatError(f"symlink in portable INT4 assets: {path}")
        if not path.is_file():
            continue
        relative = path.relative_to(backend["data"])
        allowed = relative.as_posix() == "settings.txt"
        if relative.parts[0] == "shaders":
            allowed = path.suffix in (".spv", ".txt", ".iu4", ".json")
        elif len(relative.parts) == 2 and relative.parts[0] in ("vit", "vit-sink"):
            allowed = bool(re.fullmatch(r"b1[1-8](?:\.(?:ex|qkv))?\.(?:fix|mu|aq)\.bin", path.name)
                           or re.fullmatch(r"b1[1-8]\.perm\.bin", path.name) or path.name == "rot.txt")
        if not allowed:
            raise FormatError(f"unexpected file in portable INT4 data: {relative}")
        files["int4/dlssnr-amd/" + DATA_DIRECTORY + "/" + relative.as_posix()] = path
    return files


def table_shapes(folder):
    result = {}
    for path in sorted(folder.glob("*.fix.bin")):
        if not re.fullmatch(r"b1[1-8](?:\.(?:ex|qkv))?\.fix\.bin", path.name):
            raise FormatError(f"unexpected Small Ultra table: {path}")
        data = path.read_bytes()
        if len(data) < 24:
            raise FormatError(f"truncated INT4 table: {path}")
        magic, n, k, rotation, escapes, _ = struct.unpack_from("<6I", data)
        if (magic != 0x58463449 or not n or not k or k % 128 or n * k > 1 << 28
                or rotation not in (1, 2, 4, 8, 16, 32, 64) or k % rotation
                or len(data) != 24 + n + (n * k + 3) // 4 + escapes * 8):
            raise FormatError(f"invalid INT4 table: {path}")
        prefix = path.name[:-len(".fix.bin")]
        mu, aq = folder / (prefix + ".mu.bin"), folder / (prefix + ".aq.bin")
        if not mu.is_file() or mu.stat().st_size not in (k * 8, k * 8 + n * 4):
            raise FormatError(f"invalid INT4 calibration means: {mu}")
        if not aq.is_file() or aq.stat().st_size != k * 8:
            raise FormatError(f"invalid INT4 input quantizer: {aq}")
        result[prefix] = {"n": n, "k": k, "rotation": rotation}
    if not result:
        raise FormatError(f"no Small Ultra correction tables: {folder}")
    return result


def prepare_rtn_tables(source, destination):
    """Use current weights with bounded RTN, retaining runtime input quantizers.

    Stock GPTQ corrections can move a custom weight beyond [-8,7] and wrap
    when packed into a nibble. Zero corrections, full row range, and no
    stock learned output shift give ordinary round-to-nearest quantization
    through the exact same native decoder and model-key calculation.
    """
    shutil.copytree(source, destination)
    for folder in (destination / "vit", destination / "vit-sink"):
        shapes = table_shapes(folder)
        for prefix, shape in shapes.items():
            path = folder / (prefix + ".fix.bin")
            header = list(struct.unpack_from("<6I", path.read_bytes()))
            header[4] = 0
            n, k = shape["n"], shape["k"]
            path.write_bytes(struct.pack("<6I", *header) + bytes(n + (n * k + 3) // 4))
            mu = folder / (prefix + ".mu.bin")
            mu.write_bytes(mu.read_bytes()[:k * 8])


def fnv1a(data):
    value = FNV_OFFSET
    for byte in data:
        value = ((value ^ byte) * FNV_PRIME) & 0xffffffffffffffff
    return value


def validate_pack(path, expected):
    data = path.read_bytes()
    if len(data) < 20 or data[:8] != b"NRI4WGT1":
        raise FormatError(f"invalid INT4 pack: {path}")
    count, stored_hash = struct.unpack_from("<IQ", data, 8)
    if count != len(expected):
        raise FormatError(f"incorrect INT4 matrix count: {count}, expected {len(expected)}")
    at, entries = 20, {}
    for _ in range(count):
        if at + 4 > len(data):
            raise FormatError("truncated INT4 index")
        length, = struct.unpack_from("<I", data, at)
        at += 4
        if not 0 < length <= 256 or at + length + 16 > len(data):
            raise FormatError("invalid INT4 entry name")
        try:
            name = data[at:at + length].decode("ascii")
        except UnicodeDecodeError as exc:
            raise FormatError("invalid INT4 entry name") from exc
        at += length
        n, k, key = struct.unpack_from("<IIQ", data, at)
        at += 16
        if name in entries or name not in expected or (n, k) != (expected[name]["n"], expected[name]["k"]):
            raise FormatError(f"unexpected INT4 matrix: {name}")
        end = at + n * k // 2 + n * 8
        if end > len(data):
            raise FormatError(f"truncated INT4 matrix: {name}")
        scales = data[at + n * k // 2:end]
        for index, (value,) in enumerate(struct.iter_unpack("<f", scales)):
            if not math.isfinite(value) or (index < n and value <= 0):
                raise FormatError(f"invalid INT4 scale/constant: {name}")
        entries[name] = {"n": n, "k": k, "model_key": f"{key:016x}"}
        at = end
    if at != len(data) or fnv1a(memoryview(data)[20:]) != stored_hash:
        raise FormatError(f"damaged INT4 pack checksum or trailing data: {path}")
    return {"sha256": hashlib.sha256(data).hexdigest(), "bytes": len(data), "entries": len(entries), "matrices": entries,
            "payload_fnv1a": f"{stored_hash:016x}"}


def generate(optimized, backend, stage, stock_optimized_sha):
    custom = sha256(optimized) != stock_optimized_sha
    mode = "custom_rtn" if custom else "stock_gptq_recovery"
    source = backend["data"]
    expected = [table_shapes(source / name) for name in ("vit", "vit-sink")]
    log_dir = stage / "logs"
    log_dir.mkdir(exist_ok=True)
    result = {}
    # The generator stops before device creation; inherited runtime settings
    # must not redirect it to installed weights or a different model.
    env = {k: v for k, v in os.environ.items() if not k.startswith(("NR_", "DLSSNR_"))}
    with tempfile.TemporaryDirectory(prefix="int4-", dir=stage) as tmp:
        data = source
        if custom:
            data = Path(tmp) / DATA_DIRECTORY
            prepare_rtn_tables(source, data)
        for index, name in enumerate(OUTPUTS):
            output = stage / name
            command = [str(backend["tool"]), "--network", NETWORK]
            if index:
                command.append("--sink")
            command += [str(optimized), str(data), str(output)]
            print(f"Generating {name} ({mode}, CPU) ...", flush=True)
            run = subprocess.run(command, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            (log_dir / (name + ".log")).write_text(run.stdout)
            if run.returncode:
                raise FormatError(f"INT4 generator failed ({run.returncode}):\n{run.stdout[-4000:]}")
            info = validate_pack(output, expected[index])
            if not custom and info["sha256"] != checksum(backend["checksums"][index]):
                raise FormatError(f"{name}: stock INT4 output does not match its reference checksum")
            info.update(mode=mode, source_optimized_sha256=sha256(optimized),
                        generator_sha256=sha256(backend["tool"]),
                        calibration="Stock activation quantizers and calibration means; custom weights are not GPTQ-refitted.",
                        input_quantizer_sha256={p.name: sha256(p) for p in sorted(
                            (source / ("vit-sink" if index else "vit")).glob("*.aq.bin"))})
            result[name] = info
    return result
