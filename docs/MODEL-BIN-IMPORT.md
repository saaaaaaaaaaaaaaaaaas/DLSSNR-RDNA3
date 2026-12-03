# Importing custom small-model weights

The importer converts a custom `WEIGHTS_CC_SMALL_FP8` resource into this
project's `NRMODEL1` containers. It runs on the CPU with Python 3 and the
existing unpackers. Default outputs are:

| File | Contents |
| --- | --- |
| `CC_SMALL_FP8.bin` | Imported custom weights, using the original network |
| `CC_SMALL_FP8_OPTIMIZED.bin` | Custom/stock-fitted hybrid including `performance/` and `performance-sink/` entries |
| `CC_SMALL_FP8_EXPERIMENTAL.bin` | Custom/stock-fitted hybrid for the legacy experimental network |
| `CC_SMALL_FP8_OPTIMIZED_INT4.bin` | Ultra Performance's regular INT4 weights (`--int4`) |
| `CC_SMALL_FP8_OPTIMIZED_INT4_SINK.bin` | Ultra Performance's sink INT4 weights (`--int4`) |

## Acceptance matrix

| Feature | Required behavior | Verification |
| --- | --- | --- |
| Raw FP8 resource | Validate the complete small-model layout before unpacking | Private resource and malformed-input checks |
| Existing normal pack | Accept the original entry names, sizes and finite weights | Stock SHA-256 reproduced |
| Folder of variants | Select by contents; reject ambiguous sets and FP16/INT8 layouts | Private set and synthetic ambiguity checks |
| Normal output | Preserve existing unpacker output bytes | Custom output matches the independent conversion |
| Optimized hybrid | Recover fitted entries and both Performance prefixes from the unchanged base | Official stock SHA-256 and entry provenance checked |
| Legacy experimental hybrid | Preserve the existing fitted-entry behavior | Official stock SHA-256 and entry provenance checked |
| Asset paths | Resolve current source, package, portable and explicit asset-root layouts | Unit tests and portable CLI run |
| File handling | Refuse existing output and stage all model outputs together | Failure and overwrite checks |
| Distribution | Build an archive from a model-free allowlist | Archive contents audited; private weights stay under ignored artifacts/ |
| Ultra INT4 | Generate regular and sink packs from the imported optimized weights on the CPU | Both stock hashes, custom RTN arithmetic, model keys and portable output checked |

## Portable usage

Linux and Python 3 are required. The full portable archive's native INT4
backend targets Linux x86-64 and is statically linked. No GPU, Python
packages, compiler or shader build is needed for conversion. Replace every
`/path/to/...` with your path:

```sh
mkdir -p "/path/to/tools"
tar -xzf "/path/to/dlssnr-small-model-tool.tar.gz" -C "/path/to/tools"
cd "/path/to/tools/dlssnr-small-model-tool"

python3 model-tools/import_small_model.py "/path/to/weights-set" \
    --reference-small "/path/to/original/CC_SMALL_FP8.bin" \
    --int4 \
    --output "/path/to/output/custom-model"
```

Input can be a raw FP8 `.bin`, a directory of `.bin` variants, or an existing
**normal** `CC_SMALL_FP8.bin` pack. Folder selection uses contents, not a
filename CRC or the word "FP8". Multiple different supported models require
an explicit input file. FP16/INT8 resources made for modified NVIDIA DLLs
have another layout and are rejected. Other model architectures/revisions
require a different importer.

`--reference-small` must name an unchanged stock `CC_SMALL_FP8.bin` extracted
from DLL 310.9.16, or a directory containing it. Its SHA-256 must be
`7e966e2639dbec6596aa0bac3b8761137d2c40ca8cb4aca30df7ca10043c6e33`.
Keep this file separately if the game's installed model has been replaced.
The original model is supplied by the user, not bundled with the tool.
Using the stock normal pack as input also works without `--reference-small`
and reproduces all three stock outputs.

The output directory must not exist. The importer validates names, sizes,
data bounds and finite weights, stages all outputs, then publishes the
directory. `import-report.json` lists output hashes, fitted replacements,
added entries and preserved custom-entry counts. Raw imports also save
unpacker logs. Existing source/model files remain unchanged.

To produce only normal weights, without an original reference:

```sh
python3 model-tools/import_small_model.py "/path/to/new-weights.bin" \
    --small-only --output "/path/to/output/normal-model"
```

To produce normal and optimized weights, omitting the legacy experimental:

```sh
python3 model-tools/import_small_model.py "/path/to/new-weights.bin" \
    --reference-small "/path/to/original/CC_SMALL_FP8.bin" \
    --variants optimized --output "/path/to/output/optimized-model"
```

`--variants experimental` retains the previous two-output workflow.
Omit `--int4` for FP8-only conversion. INT4 generation requires the optimized
variant and cannot be combined with `--small-only` or experimental-only output.

## Ultra Performance INT4

The full portable archive contains the project's native CPU generator and
Small Ultra calibration/contract data under `int4/`. The generator stops
before creating a Vulkan device. The importer creates both the regular pack
and the sink pack, checks their matrix shapes, finite scales/constants and
payload checksums, and records the optimized source hash and model keys.

For source checkouts or an FP8-only portable archive, provide a matching
unpacked Linux package containing the generator and recovery tables:

```sh
python3 model-tools/import_small_model.py "/path/to/new-weights.bin" \
    --reference-small "/path/to/original/CC_SMALL_FP8.bin" \
    --int4 --int4-package "/path/to/unpacked-linux-package" \
    --output "/path/to/output/custom-model"
```

An unchanged stock optimized model uses the original GPTQ recovery tables;
both outputs must match the package's official SHA-256 values. Custom
optimized weights use **RTN** (round-to-nearest) with the existing runtime
activation quantizers and calibration means. Temporary correction tables
select full row range, zero GPTQ corrections and zero stock learned output
shifts. The unchanged native decoder performs the Hadamard rotation,
quantization, folded constants and model-key calculation. Original tables
are preserved.

GPTQ corrections fitted to the original weights can move a new weight outside
the signed INT4 range and wrap during nibble packing. They are therefore not
reused for custom weights. Custom RTN is not a new GPTQ fit or activation
calibration; its image quality needs a separate reference. The report names
the mode `custom_rtn` or `stock_gptq_recovery` and records the input quantizers
and CPU generator hashes.

## Current paths and installation

Keep these portable folders together:

```text
dlssnr-small-model-tool/
  model-tools/
    import_small_model.py
    descriptor-CC_SMALL_FP8.json
    model-files-CC_SMALL_FP8.txt
    ...unpacker scripts...
  CC_SMALL_FP8_OPTIMIZED/
    CC_SMALL_FP8_OPTIMIZED.delta
    CC_SMALL_FP8_OPTIMIZED.bin.sha256
  experimental/
    dlssnr-small-experimental.delta
    dlssnr-small-experimental.sha256
  int4/                                      # full portable archive
    dlssnr-int4-weights
    CC_SMALL_FP8_OPTIMIZED_INT4.bin.sha256
    CC_SMALL_FP8_OPTIMIZED_INT4_SINK.bin.sha256
    dlssnr-amd/CC_SMALL_FP8_OPTIMIZED-ultra/
      settings.txt
      shaders/
      vit/
      vit-sink/
```

The importer also resolves data from a checkout's `linux/data/` or an
unpacked Linux package. If fitted assets are elsewhere, add
`--assets "/path/to/project-or-package"`; it searches that directory,
its `data/`, and its `linux/data/`. Metadata and unpacker scripts remain
beside the importer in `model-tools/`.

From a source checkout, replace `model-tools/import_small_model.py` in the
commands with `linux/package/model-tools/import_small_model.py`. Paths are
resolved from the script location, so absolute script/input/output paths
work from any current directory.

For installation, close the game and back up its existing models. Copy the
generated `.bin` files to `/path/to/game/dlssnr-amd/`. The corresponding
shaders must already be installed. Select the model with `[Network] Model`:
`CC_SMALL_FP8`, `CC_SMALL_FP8_OPTIMIZED`, or `CC_SMALL_FP8_EXPERIMENTAL`.
The optimized level is `[CC_SMALL_FP8_OPTIMIZED] Layers=Quality` or
`Performance` (Balanced uses Quality).

For Ultra Performance, install both INT4 files generated by `--int4` alongside
their matching `CC_SMALL_FP8_OPTIMIZED.bin`, keep the package's Ultra shaders
and activation quantizers, and select `Layers=Ultra Performance`. The runtime
chooses the regular or sink pack for its frame extent. Mixing stock or other
models' INT4 packs with custom FP8 weights produces mismatched model keys.
The report records `ultra_int4_generated: true` when both packs were generated.
Without `--int4`, use Quality or Performance for custom optimized weights.

## Hybrid semantics

Fitted stock layers implement changed activations and attention. A full
optimized/experimental version of new trained weights requires new fitting.
The tool recovers actual fitted bytes from the original model and verifies
the complete official output checksum before placing those bytes in the
custom model. It never applies a stock bytewise XOR delta to custom weights.

The current optimized delta replaces **52 base entries**, adds **14 entries**
under `performance/` and `performance-sink/`, and preserves **203 custom
entries**: **269 total**. Added entries are recovered relative to the
unchanged original, even when the delta also replaces their base entry.
The legacy experimental delta replaces **64 entries**, preserving **191**:
**255 total**. The report lists the exact provenance for each hybrid.

These are hybrid approximations, without new calibration. Container and
checksum checks do not establish image quality, the strength of an effect,
equivalence to a custom NVIDIA DLL, or game performance.

## Building and verification

Build the portable archive from the current checkout:

```sh
python3 linux/build/build_model_import_tool.py \
    --int4-package "/path/to/unpacked-linux-package" \
    --output "/path/to/output/dlssnr-small-model-tool.tar.gz"
python3 linux/test/test_import_small_model.py -v
python3 linux/test/test_small_int4.py -v
```

The archive builder includes only the importer, its unpackers and named
metadata, both fitted deltas/checksums, the guide, and the license. With
`--int4-package` it additionally includes the native decoder, official INT4
checksums, the Small Ultra calibration tables, project shaders/contract
markers and attribution. A strict allowlist excludes generated model packs
and learned INT4 weights. It refuses an existing archive. Omitting the flag
builds the smaller FP8-only archive.

CPU tests use synthetic fixtures: malformed resources/packs, ambiguous
inputs, non-finite weights, bad deltas/checksums, Performance/sink additions,
agreement with upstream `delta_weights.py`, asset discovery and the portable
archive, RTN table preparation, INT4 pack integrity and CPU backend failures.
Local private-file checks reproduce all five stock hashes, verify custom
hybrid entry provenance and sample exact RTN scales, nibbles, constants and
the source-dependent runtime key with independently decoded FP8 matrices.
GPU inference and visual validation remain unrun. Runtime/shaders, original
extraction checksums and goldens are unchanged.
