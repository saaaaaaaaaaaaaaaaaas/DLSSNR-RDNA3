#!/usr/bin/env python3
"""Build a portable small-model importer from an explicit model-free file list."""
import argparse
from pathlib import Path
import shutil
import sys
import tarfile
import tempfile


ROOT = Path(__file__).resolve().parents[2]
TOOLS = "linux/package/model-tools"
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / TOOLS))
import small_int4
FILES = {
    **{f"model-tools/{name}": f"{TOOLS}/{name}" for name in (
        "import_small_model.py", "small_int4.py", "inspect_nr.py", "pack_model.py", "unpack_postblock.py",
        "unpack_preblock.py", "unpack_splitswin.py", "unpack_swin_family.py", "unpack_vit.py",
        "descriptor-CC_SMALL_FP8.json", "model-files-CC_SMALL_FP8.txt")},
    "CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.delta":
        "linux/data/CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.delta",
    "CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.bin.sha256":
        "linux/data/CC_SMALL_FP8_OPTIMIZED/CC_SMALL_FP8_OPTIMIZED.bin.sha256",
    "experimental/dlssnr-small-experimental.delta": "linux/data/experimental/dlssnr-small-experimental.delta",
    "experimental/dlssnr-small-experimental.sha256": "linux/data/experimental/dlssnr-small-experimental.sha256",
    "README.md": "docs/MODEL-BIN-IMPORT.md",
    "LICENSE": "LICENSE",
}


def build(output, int4_package=None):
    output = output.expanduser().absolute()
    if output.exists() or output.is_symlink():
        raise ValueError(f"output already exists: {output}")
    for source in FILES.values():
        if not (ROOT / source).is_file():
            raise ValueError(f"missing portable asset: {source}")
    files = {name: ROOT / source for name, source in FILES.items()}
    if int4_package is not None:
        files.update(small_int4.portable_files(int4_package))
        files["THIRD_PARTY.md"] = ROOT / "THIRD_PARTY.md"
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".import-tool-", dir=output.parent) as tmp:
        archive = Path(tmp) / "tool.tar.gz"
        with tarfile.open(archive, "w:gz") as tar:
            for name, source in files.items():
                tar.add(source, arcname=f"dlssnr-small-model-tool/{name}", recursive=False)
        # Refuse replacement even if another process created the target meanwhile.
        with output.open("xb") as target, archive.open("rb") as src:
            shutil.copyfileobj(src, target)
    print(f"{output}: {len(files)} files, {output.stat().st_size} bytes; no model weights")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", "-o", required=True, type=Path, help="new .tar.gz archive")
    parser.add_argument("--int4-package", type=Path, help="include a Linux package's CPU generator and Small Ultra calibration assets")
    args = parser.parse_args()
    try:
        build(args.output, args.int4_package)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"Error: {exc}\n")


if __name__ == "__main__":
    main()
