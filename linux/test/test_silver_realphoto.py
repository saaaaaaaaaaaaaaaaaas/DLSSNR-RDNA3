#!/usr/bin/env python3
"""Synthetic checks for the private Silver transplant experiment."""
import json
import math
from pathlib import Path
import struct
import tempfile
import unittest

import build_silver_realphoto as experiment


class SilverExperimentTests(unittest.TestCase):
    def test_mapping_preserves_layer_family_and_channels(self):
        root = experiment.ROOT / "linux/package/model-tools"
        small = json.loads((root / "descriptor-CC_SMALL_FP8.json").read_text())
        silver = json.loads((root / "descriptor-CC_SILVER_AARDWOLD.json").read_text())
        targets = {(b["index"], l["index"]): l for b in silver["blocks"] for l in b["layers"]}
        seen = set()
        for block in small["blocks"]:
            for layer in block["layers"]:
                key = experiment.BLOCK_MAP[block["index"]], layer["index"]
                self.assertNotIn(key, seen)
                seen.add(key)
                for field in ("type", "input_channels", "output_channels"):
                    self.assertEqual(layer[field], targets[key][field])
        self.assertEqual(len(seen), 76)
        self.assertEqual(len(targets) - len(seen), 76)

    def test_replacement_keeps_whole_fp16_and_fp32_elements(self):
        for fmt, value in (("e", 1.0009765625), ("f", 1.0000001192092896)):
            original = struct.pack("<2" + fmt, 1.0, 2.0)
            trained = struct.pack("<2" + fmt, value, 2.0)
            target = struct.pack("<2" + fmt, 100.0, 200.0)
            width = struct.calcsize(fmt)
            result, counts = experiment.replace_changed(original, trained, target, [(0, width * 2, width)])
            self.assertEqual(struct.unpack("<2" + fmt, result), (value, 200.0))
            self.assertEqual(counts[width], 1)
        result, _ = experiment.replace_changed(b"\x01\x02", b"\x01\x03", b"\x04\x05", [(0, 2, 1)])
        self.assertEqual(result, b"\x04\x03")

    def test_no_changes_produce_identity(self):
        for width in (1, 2, 4):
            result, counts = experiment.replace_changed(bytes(16), bytes(16), b"x" * 16, [(0, 16, width)])
            self.assertEqual(result, b"x" * 16)
            self.assertEqual(sum(counts.values()), 0)

    def test_raw_qkv_header_uses_fp32_and_matrix_uses_fp8(self):
        name = "inventory/weights/block11.layer2.layer.bin"
        self.assertEqual(experiment.storage_ranges(name, 1152, {name: [(128, 1024)]}, {}),
                         [(0, 128, 4), (128, 1152, 1)])
        self.assertEqual(experiment.storage_ranges("scalar", 80, {}, {}), [(0, 80, 2)])

    def test_fp8_roundtrip_and_ties(self):
        for code in range(256):
            if code & 127 == 127:
                continue
            self.assertEqual(experiment.e4_encode(experiment.e4_decode(code)), code)
        self.assertEqual(experiment.e4_encode(1.0625), 0x38)
        self.assertEqual(experiment.e4_encode(1.1875), 0x3a)
        self.assertEqual(experiment.e4_encode(1000.0), 0x7e)

    def test_merged_value_projection_preserves_qk(self):
        qkv = bytes([1] * (64 * 32)) + bytes(experiment.e4_encode(float(n == k))
                                          for n in range(32) for k in range(32))
        output = bytes(experiment.e4_encode(2.0 * (n == k)) for n in range(32) for k in range(32))
        merged = experiment.merged_qkv(qkv, output)
        self.assertEqual(merged[:64 * 32], qkv[:64 * 32])
        self.assertEqual(merged[64 * 32:], output)

    def test_fixed_bias_encodes_probabilities_in_correct_storage(self):
        indices = {experiment.bias_storage_index(i, j) for i in range(64) for j in range(64)}
        self.assertEqual(indices, set(range(4096)))
        encoded = struct.unpack("<4096e", experiment.fixed_bias(bytes(8192)))
        self.assertTrue(all(math.isfinite(v) for v in encoded))
        decoded = [(v * 0.044921875 + 1.30078125) for v in encoded]
        self.assertTrue(all(0.01 < v < 0.02 for v in decoded))
        self.assertAlmostEqual(sum(decoded[:64]), 1.0, delta=0.03)

    def test_only_changed_int4_tables_lose_stock_corrections(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "source"
            for folder, name in (("vit", "b31"), ("swin", "b15l0.ex")):
                p = source / folder
                p.mkdir(parents=True)
                (p / (name + ".fix.bin")).write_bytes(struct.pack("<6I", 0x58463449, 2, 2, 1, 1, 0)
                                                      + b"\x08\x08\xff" + bytes(8))
                (p / (name + ".mu.bin")).write_bytes(bytes(16) + b"abcdefgh")
            target = root / "target"
            experiment.rtn_selected(source, target, ["b31"])
            self.assertEqual((target / "swin/b15l0.ex.fix.bin").read_bytes(),
                             (source / "swin/b15l0.ex.fix.bin").read_bytes())
            self.assertEqual((target / "swin/b15l0.ex.mu.bin").read_bytes(),
                             (source / "swin/b15l0.ex.mu.bin").read_bytes())
            self.assertEqual((target / "vit/b31.mu.bin").stat().st_size, 16)
            self.assertEqual((target / "vit/b31.fix.bin").read_bytes()[24:], bytes(3))
            self.assertEqual(struct.unpack_from("<6I", (source / "vit/b31.fix.bin").read_bytes())[4], 1)


if __name__ == "__main__":
    unittest.main()
