"""Check the RDNA4 shifted exponential and optionally generate a Wide test shader.

Run from the repository root. Pass an output .comp path for the experimental
shader and compile with the same defines as the target g_vitattn.spv.
"""
import argparse
from pathlib import Path

import numpy as np


def packed(y, bias):
    h = y.astype(np.float16).view(np.uint16).astype(np.uint32)
    pair = h | (h[::-1] << 16)
    return (pair << 4) + np.uint32(bias)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', nargs='?', type=Path)
    args = parser.parse_args()
    x = np.arange(65536, dtype=np.uint16).view(np.float16).astype(np.float64)
    x = x[np.isfinite(x)]
    # Binary64 holds the exact product and sum before rounding to binary16.
    base = np.clip(x * 0.08953857421875 + 1.708984375, 1.439453125, 1.9775390625)
    shifted = np.clip(x * 0.044769287109375 + 0.86572265625, 0.73095703125, 1)
    np.testing.assert_array_equal(packed(base, 0x3FFC4000), packed(shifted, 0x7E8C7E90))
    print(f'{len(x)} finite half inputs matched in both lanes')
    if args.output:
        src = Path('linux/shaders/rdna3/vit_attn.comp').read_text()
        start = src.index('{', src.index('f16vec2 nr_vit_exp2(vec2 x)')) + 1
        end = src.index('}', start)
        with args.output.open('x') as f:
            f.write(src[:start] + """
    const f16vec2 y = max(clamp(fma(f16vec2(x), f16vec2(NR_F16(0.044769287109375)),
                                                f16vec2(NR_F16(0.86572265625))),
                               f16vec2(NR_F16(0.0)), f16vec2(NR_F16(1.0))),
                          f16vec2(NR_F16(0.73095703125)));
    return unpackFloat2x16((packFloat2x16(y) << 4u) + 0x7e8c7e90u);
""" + src[end:])


if __name__ == '__main__':
    main()
