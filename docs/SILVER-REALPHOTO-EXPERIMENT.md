# Silver Ultra with RealPhoto small-model changes

This is a private weight-transplant experiment, not a trained Silver model.
The source is the normal RealPhoto small-model pack and its unchanged Small
reference. Changed FP8, FP16 and FP32 elements are replaced with RealPhoto's
absolute values in shape-compatible Silver layers. Unchanged elements and
extra Silver layers remain from their Silver reference.

| Area | Acceptance |
| --- | --- |
| Inputs | Verify both unchanged references and the official Silver Optimized model; source weights remain private. |
| Mapping | Cover every used Small entry with an explicit unique Silver block/layer mapping, preserving dtype and size. Record window-shift differences. |
| Replacement | Compare whole numerical elements, not individual bytes of FP16/FP32 values. Keep every unmodified destination element. |
| Optimized representation | Record fixed-attention/merged-V conversions separately; raw logits must not be treated as encoded probabilities. Silver's optimized activations remain in use. |
| Ultra INT4 | Rebuild with the native Silver decoder. Retain original GPTQ recovery only where source-dependent keys are unchanged; use bounded RTN elsewhere. |
| Validation | Check all transplant provenance, finite values, reference checksums, INT4 integrity/model keys, and unchanged matrices. Do not overwrite original goldens. |
| Delivery | Publish private artifacts locally for manual testing; do not change game files or distribute learned weights. GPU/image quality remains unverified until tested. |

## Mapping and representation

The explicit map is in `linux/test/build_silver_realphoto.py` and the generated
report. Small's encoder stage-entry/downsample blocks map to Silver's stage
entry/downsample blocks. Its two encoder C=512 blocks map to Silver 23/30;
ViT 11-18 map to 31-38; decoder input 19 maps to 39; decoder C=512 blocks
20/21 map to 41/47. The first shifted decoder block is selected for 20.
The remaining decoder blocks map to their upsample/outview counterparts.
All 76 Small layers have matching family/channel dimensions in 76 of Silver's
152 layers; the extra 76 Silver layers remain unchanged.

Small 22/26/28 map to Silver 48/62/66 with a different shifted-window context.
This is deliberate and uncalibrated. Matrix shape agreement does not imply
that feature channels have the same meaning in these independently trained
networks.

The normal Silver output keeps every changed storage element at RealPhoto's
absolute value and every other element at Silver's original value. Signed
zero/padding representation changes are compared as whole storage elements.
The optimized output applies the same replacements on its fitted reference,
including the applicable `performance/` copies.

Ultra's transformed fields need additional conversion. For mapped blocks
66, 69 and 70, the V rows are rebuilt as the output projection times V and
rounded to the existing FP8 format. Fixed-attention tables for mapped blocks
66/70 and Performance copies 0/1/4 are rebuilt with softmax of the updated
positional bias, then encoded in the affine FP16 representation expected
by the host. They are **bias-only approximations**, not fitted attention
tables. Dynamic Q/K operations removed by Ultra remain absent; storing their
updated parameters does not restore those operations. Silver's optimized
activations remain in use without new fitting.

## Results

The private RealPhoto-R5-EMA1500 build covered all **255 changed Small
entries**. Its normal Silver pack has **599 entries**, and the optimized
pack has **627**. The native Silver decoder produced **60 INT4 matrices**:
30 with changed source-dependent keys use bounded RTN with the existing
input quantizers and calibration means; 30 unchanged matrices retain their
original GPTQ data byte for byte. All generated keys match the probe of the
transplanted FP8 model. Stock GPTQ corrections are never reused for changed
matrices.

The report includes input/output hashes, source/destination names, storage
element change counts, representation conversions, quantization modes and
limitations. The verification file checks every normal-model element and
unchanged destination entry. Eight synthetic CPU tests cover mapping,
whole-element replacement, FP8 rounding, merged projections, fixed-bias
encoding and selective INT4 tables. The no-change identity build reproduced
all three official Silver hashes. GPU inference, temporal stability
and real-game image quality are not established by these checks.

## Reproducing the build

Use normal model packs for both Small inputs. References must be unchanged
official models; the script verifies them before writing any output.

```sh
python3 linux/test/build_silver_realphoto.py \
    --small-original "/path/to/original/CC_SMALL_FP8.bin" \
    --realphoto "/path/to/realphoto/CC_SMALL_FP8.bin" \
    --silver-original "/path/to/original/CC_SILVER_AARDWOLD.bin" \
    --silver-optimized "/path/to/original/CC_SILVER_AARDWOLD_OPTIMIZED.bin" \
    --int4-package "/path/to/unpacked-linux-package" \
    --output "/path/to/output/silver-realphoto"
python3 linux/test/test_silver_realphoto.py -v
```

The output directory must not exist. The CPU backend and Silver Ultra tables
are taken from the matching Linux package. Source weights and tables are not
modified. The script does not build or install any new runtime or shaders.

## Manual testing

Close the game and preserve its existing model files. Put the generated
`CC_SILVER_AARDWOLD_OPTIMIZED.bin` and
`CC_SILVER_AARDWOLD_OPTIMIZED_INT4.bin` together in
`/path/to/game/dlssnr-amd/`, with the matching installed Silver Ultra shaders
and calibration data. Select `CC_SILVER_AARDWOLD_OPTIMIZED` and its
`Layers=Ultra Performance` setting. Silver uses one INT4 pack, without a
Small-style sink file.

The generated `CC_SILVER_AARDWOLD.bin` is an additional full-attention
transplant for comparison. Installing it is optional; select the ordinary
Silver network to test it. Keep all generated weights private and outside
Git and distributable software packages.
