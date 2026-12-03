#!/usr/bin/env python3
"""Synthetic CPU backend tests; no learned model weights are included."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "package/model-tools"))
import small_int4 as int4


def fixture_pack():
    body = struct.pack("<I", 3) + b"b11" + struct.pack("<IIQ", 1, 128, 0x12345678)
    body += bytes(64) + struct.pack("<ff", 1.0, 0.0)
    return b"NRI4WGT1" + struct.pack("<IQ", 1, int4.fnv1a(body)) + body


def package(root):
    folder = root / "int4"
    data = folder / "dlssnr-amd" / int4.DATA_DIRECTORY
    (data / "shaders").mkdir(parents=True)
    (data / "settings.txt").write_text("# fixture\n")
    (data / "shaders/vit-int4.txt").write_text("fixture\n")
    for name in ("vit", "vit-sink"):
        p = data / name
        p.mkdir()
        (p / "b11.fix.bin").write_bytes(struct.pack("<6I", 0x58463449, 1, 128, 16, 1, 0)
                                       + b"\x08" + b"\xff" * 32 + struct.pack("<Ii", 0, -2))
        (p / "b11.mu.bin").write_bytes(bytes(128 * 8) + struct.pack("<f", 42.0))
        (p / "b11.aq.bin").write_bytes(struct.pack("<ff", 1.0, 0.0) * 128)
    output = fixture_pack()
    for name in int4.OUTPUTS:
        (folder / (name + ".sha256")).write_text(hashlib.sha256(output).hexdigest() + "  " + name + "\n")
    tool = folder / "dlssnr-int4-weights"
    tool.write_text("#!/usr/bin/env python3\n"
                    "from pathlib import Path\nimport sys,struct,os\n"
                    "assert not any(k.startswith(('NR_', 'DLSSNR_')) for k in os.environ)\n"
                    "data=Path(sys.argv[-2])/('vit-sink' if '--sink' in sys.argv else 'vit')\n"
                    "h=struct.unpack_from('<6I',(data/'b11.fix.bin').read_bytes())\n"
                    "if Path(sys.argv[-3]).read_bytes()==b'custom':\n"
                    " assert h[4]==0 and len((data/'b11.mu.bin').read_bytes())==128*8\n"
                    " assert set((data/'b11.fix.bin').read_bytes()[24:])=={0}\n"
                    "else: assert h[4]==1\n"
                    f"Path(sys.argv[-1]).write_bytes(bytes.fromhex('{output.hex()}'))\n")
    tool.chmod(0o755)
    return data


class Int4Tests(unittest.TestCase):
    def test_rtn_removes_stock_corrections_and_shifts_without_changing_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data = package(root)
            before = {p.relative_to(data): p.read_bytes() for p in data.rglob("*") if p.is_file()}
            target = root / "rtn"
            int4.prepare_rtn_tables(data, target)
            for folder in ("vit", "vit-sink"):
                value = (target / folder / "b11.fix.bin").read_bytes()
                self.assertEqual(struct.unpack_from("<6I", value), (0x58463449, 1, 128, 16, 0, 0))
                self.assertEqual(value[24:], bytes(33))
                self.assertEqual((target / folder / "b11.mu.bin").stat().st_size, 128 * 8)
                self.assertEqual((target / folder / "b11.aq.bin").read_bytes(),
                                 before[Path(folder) / "b11.aq.bin"])
            self.assertEqual(before, {p.relative_to(data): p.read_bytes() for p in data.rglob("*") if p.is_file()})

    def test_pack_integrity_shape_and_finite_values(self):
        expected = {"b11": {"n": 1, "k": 128}}
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "pack"
            good = fixture_pack()
            path.write_bytes(good)
            self.assertEqual(int4.validate_pack(path, expected)["entries"], 1)
            for damaged in (good[:-1], good + b"\0", good[:-1] + b"\x80"):
                path.write_bytes(damaged)
                with self.assertRaises(int4.FormatError):
                    int4.validate_pack(path, expected)
            for scale in (float("nan"), float("inf"), 0.0, -1.0):
                bad = bytearray(good)
                struct.pack_into("<f", bad, len(bad) - 8, scale)
                path.write_bytes(bad)
                with self.assertRaisesRegex(int4.FormatError, "scale/constant"):
                    int4.validate_pack(path, expected)
            path.write_bytes(good)
            with self.assertRaises(int4.FormatError):
                int4.validate_pack(path, {"other": {"n": 1, "k": 128}})

    def test_backend_discovery_and_model_free_asset_allowlist(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data = package(root)
            backend = int4.find_backend(root)
            self.assertEqual(backend["data"], data)
            files = int4.portable_files(root)
            self.assertIn("int4/dlssnr-int4-weights", files)
            self.assertTrue(any(n.endswith("b11.fix.bin") for n in files))
            self.assertFalse(any(n.endswith(int4.OUTPUTS) for n in files))
            (data / "vit/b11.w4.bin").write_bytes(b"must not package learned weights")
            with self.assertRaisesRegex(int4.FormatError, "unexpected file"):
                int4.portable_files(root)
            with self.assertRaisesRegex(int4.FormatError, "--int4-package"):
                int4.find_backend(root / "missing")

    def test_custom_and_stock_generation_use_different_table_modes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            data = package(root)
            original = (data / "vit/b11.fix.bin").read_bytes()
            backend = int4.find_backend(root)
            for content, mode in ((b"custom", "custom_rtn"), (b"stock", "stock_gptq_recovery")):
                stage = root / mode
                stage.mkdir()
                optimized = stage / "optimized.bin"
                optimized.write_bytes(content)
                report = int4.generate(optimized, backend, stage, hashlib.sha256(b"stock").hexdigest())
                self.assertEqual(set(report), set(int4.OUTPUTS))
                for name, info in report.items():
                    self.assertEqual(info["mode"], mode)
                    self.assertEqual((stage / name).read_bytes(), fixture_pack())
                    self.assertEqual(info["source_optimized_sha256"], hashlib.sha256(content).hexdigest())
            self.assertEqual((data / "vit/b11.fix.bin").read_bytes(), original)

    def test_generator_failure_is_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            package(root)
            backend = int4.find_backend(root)
            backend["tool"].write_text("#!/bin/sh\necho fixture-failure\nexit 7\n")
            stage = root / "stage"
            stage.mkdir()
            optimized = stage / "optimized"
            optimized.write_bytes(b"stock")
            with self.assertRaisesRegex(int4.FormatError, "fixture-failure"):
                int4.generate(optimized, backend, stage, hashlib.sha256(b"stock").hexdigest())
            self.assertFalse(any((stage / name).exists() for name in int4.OUTPUTS))


if __name__ == "__main__":
    unittest.main()
