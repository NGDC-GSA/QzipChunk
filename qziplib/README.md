# Qziplib

Qziplib is a C/C++ SDK for FASTQ compression, decompression and integrity
verification. SDK **0.1.0** uses C ABI **2** and QZ archive format **1.1.1**.

File and block APIs use the same codecs in `src/core/`. The library owns the
algorithms and format rules. Applications such as the Qzip CLI can
provide their own queues and worker pools around SDK contexts and blocks.
Whole-file compression, decompression and verification also provide bounded
block workers configured by options.thread_count.

## Features

- One public C header, `qzip.h`, usable from C99 and C++.
- Opaque handles, explicit ownership and status returns.
- Optional `qzip.hpp` C++17 wrappers with move-only RAII handles.
- BIT2, BWT/BCM and reference-based sequence compression.
- File byte streams, individual FASTQ records, record batches and compressed blocks.
- Reusable record caches and codec contexts.
- Configurable block workers for the three whole-file helpers, with ordered results.
- Multiple members in one QZ archive.
- Custom synchronous I/O callbacks, including forward-only readers and writers.
- Static and shared libraries, CMake packages and pkg-config metadata.
- Bundled third-party sources in `external/`; default builds work offline.

The current data model is four-line FASTQ. BAM, CRAM and other omics formats
are not implemented in this release.

## Build and install

The SDK requires CMake 3.18 or later and a C11 compiler. The build supports
POSIX systems and Windows with a MinGW-compatible toolchain.
The public C API remains compatible with C99. The library uses C11 thread-local
state and atomic reference counts. Whole-file workers use POSIX threads;
CMake resolves and propagates the platform thread dependency. Stream/cache/block
APIs remain synchronous on the calling thread.
The C++ examples and tests additionally require a C++17 compiler.

The default standalone build includes the C and C++ examples.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
cmake --install build --prefix "$PWD/install"
```

Configure a separate build to run the SDK tests.

```sh
cmake -S . -B build-tests -DCMAKE_BUILD_TYPE=Release -DQZIPLIB_BUILD_TESTS=ON
cmake --build build-tests -j4
ctest --test-dir build-tests --output-on-failure
```

For an SDK build with only a C compiler, disable the examples.

```sh
cmake -S . -B build-c -DQZIPLIB_BUILD_EXAMPLES=OFF
cmake --build build-c -j4
```

The default quality model comes only from
[`resource/universal.txt`](resource/universal.txt). During the
build, CMake validates it and generates the private `build/model/default.h`,
which is compiled into the library. Default encoding needs no model file at
runtime. Editing the text or deleting the generated header triggers regeneration
on the next build; the generator requires no Python or host executable.
The quality model guide covers platform-specific models and maintenance of
the default model. [English](docs/MODELS_EN.md) · [Chinese](docs/MODELS_ZH.md)

The streaming SDK has been exercised on macOS x86_64 with AppleClang 15.
The test suite covers CLI interoperability, pipe I/O, ordered verification and installed consumers.

### Quality measurement and complexity model tools

Enable `QZIPLIB_BUILD_TOOLS` to build the standalone C sampler
`quality_order_block` against the static SDK and copy the Python fitter
`complex_model.py` into the same `tools/` directory. Only the sampler runs
order trials. Running the fitter requires Python 3.9+ and its standard library.
Keep `quality_model/` beside the script.

```sh
cmake -S . -B build-tools -DCMAKE_BUILD_TYPE=Release -DQZIPLIB_BUILD_TOOLS=ON
cmake --build build-tools --target quality_order_block -j4
build-tools/tools/quality_order_block --in examples/data/reads.fastq --min-sym 1 > samples.csv
python3 build-tools/tools/complex_model.py --input samples.csv --dump > model.txt
build-tools/tools/quality_order_block --in examples/data/reads.fastq --min-sym 1 --model model.txt
```

The program reads plain FASTQ or `.gz` input, writes CSV to stdout and
appends to a file when given `--out`. The default batch target is 128 MiB,
counting all four canonical FASTQ lines, including `+\n`, just like the SDK
encoder. Block boundaries can differ from older samplers that omitted `+\n`.
The SDK's block limit allows `--block-mb` values from 1 to 2047.
The tool measures raw qualities
before the production encoder marks `N` positions. Use `--model FILE` to
replace the embedded model for one run. The commands above check the data flow.
For training, collect multiple runs and validate on separate input.
See the guides in [English](tools/quality_complex/README_EN.md) and
[Chinese](tools/quality_complex/README_ZH.md).

Regular installs put both tools in `bin/` and the guides in
`share/qziplib/docs/quality_complex/`. Unified SDK builds put the tools and
guides together in `lib/<platform>/<arch>/tools/`. On Windows the executable
is `quality_order_block.exe`. Use the sampler from the same SDK as the encoder.

### GitHub Actions SDK

**Build Private** always includes `tools/` and `static.sha256` alongside the
static and shared libraries for all six targets. Each release contains one SDK archive.

Download `qziplib-<version>.tar.gz` from GitHub Releases.
The archive includes this project `README.md` at its root. The SDK guides are
under `share/qziplib/docs/`. [Qziplib Releases](https://github.com/NGDC-GSA/Qziplib/releases)

The package shares `include/qzip.h` and `include/qzip.hpp` across all six
targets. Under `lib/`, Linux, macOS and Windows each have `amd64/` and `arm64/`
directories with static and shared libraries and their matching dependencies.
The archive includes C and C++ programs, sample data, and build instructions
in `examples/` at the SDK root. Start with `examples/README.md`.

Set `CMAKE_PREFIX_PATH` to the extracted SDK root. The single CMake package
configuration selects the library directory from the application's target
platform and compiler architecture. Link `Qziplib::Qziplib` for the shared
library or `Qziplib::Static` for the static library. Configure each macOS
architecture in its own build directory. For pkg-config, set
`PKG_CONFIG_PATH` to `<sdk>/lib/<platform>/<arch>/pkgconfig`.

CI builds and tests the Linux amd64 and arm64 libraries on Ubuntu 22.04
with glibc 2.35. Linking `Qziplib::Static` includes Qziplib in your executable.
Your application's final link determines which system libraries it requires.

The Windows libraries use LLVM-MinGW UCRT 20250826. Use `libqzip.dll.a` at
link time and place the matching `libqzip-2.dll` beside the application for
deployment. The DLL links winpthreads statically.
CI also builds a static consumer with `-static`.

The [build matrix](.github/workflows/build_private.yml) uploads the SDK after each of
the six matching runners tests the assembled package with both library types.
The packaging script checks the binary formats and keeps shared-library
version links in the tar archive.
[Packaging script](.github/scripts/sdk_package.py) · [Package layout and project setup](docs/SDK_EN.md#51-sdk-package-layout)

### Missing zlib-ng source header

`external/zlibng/zbuild.h` is part of the bundled source tree. CMake does not
generate it. If configuration reports `Cannot find source file: zbuild.h`, check
the source directory used by `cmake -S`:

```sh
ls -l external/zlibng/zbuild.h
```

Restore the missing header from a complete copy of the same Qziplib revision.
If it is tracked in your Git checkout, it can be restored with:

```sh
git restore --source=HEAD -- external/zlibng/zbuild.h
```

When transferring sources, exclude build directories by path. Filtering every
file with `*build*` also removes `zbuild.h`, which is needed on all architectures.
After restoring the source, use a new build directory on Apple Silicon:

```sh
cmake -S . -B build-arm64 -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build-arm64 -j4
```

## Use from a CMake project

```cmake
find_package(Qziplib 0.1.0 CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE Qziplib::Qziplib)

# When both variants are installed, select the static library explicitly:
# target_link_libraries(your_target PRIVATE Qziplib::Static)
```

Configure the application with `-DCMAKE_PREFIX_PATH=/path/to/install`.
The distribution target described below creates an SDK package under `dist/`;
that package directory can be used as the prefix directly. The installation directory is relocatable; CMake
carries the static library's private dependencies.

Alternatively, use `pkg-config --cflags --libs qzip`. Add `--static` for static
linking.

## Generate the distribution directory

`dist/` contains installed build outputs: headers, shared/static libraries,
private dependency archives, CMake/pkg-config metadata, models and documentation.
It is ignored by Git and can be deleted without losing SDK source files.
Configuring CMake and building the normal targets do not create it.

From the repository root, explicitly assemble the SDK package:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target dist -j4
```

The default directory is `dist/<platform>-<architecture>`, for example
`dist/macos-x86_64` or `dist/linux-x86_64`. The target builds the enabled SDK
libraries and their dependencies, then runs `cmake --install`. Tests and
examples are not included in the package. If the directory is deleted,
rerun the `dist` target to recreate it.

When embedded with `add_subdirectory`, the SDK exposes `qziplib_dist` and
leaves the application's own `dist` target available.

To choose a different destination:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
    -DQZIPLIB_DIST_DIR="$PWD/dist/custom-sdk"
cmake --build build --target dist -j4
```

The equivalent manual steps remain available:

```sh
cmake --build build -j4
cmake --install build --prefix "$PWD/dist/macos-x86_64"
```

Installation updates files in an existing package directory. Use a fresh or
cleared destination when changing library variants to avoid retaining outputs
from a previous installation.

## Processing model and configuration

Qziplib has three processing modules: encode, decode and validate. Whole-file
helpers and lower-level cache/block calls use the same implementation:

```text
encode:   FASTQ read_cache -> block_encode_process -> QZ write_block
decode:   QZ read_block    -> block_decode_process -> FASTQ write_cache
validate: QZ read_block    -> block_valid_process  -> verification report
```

The public functions are named `qzip_block_compress`, `qzip_block_decompress`
and `qzip_block_verify`; the original processing functions remain in `src/core`.
`src/api/encode.c`, `decode.c` and `validate.c` contain the corresponding whole-file
loops. There is one FASTQ cache representation, shared with the core codecs.
The library owns algorithms and formats; an application owns command-line
parsing and any custom scheduling. The three whole-file helpers can schedule
their own block workers; low-level APIs remain available for caller-owned pools.

Options are editable public fields. Initialization supplies defaults; assign
fields before creating a context or opening a stream:

```c
qzip_option_t options;
qzip_option_init(&options, sizeof(options));
options.codec = QZIP_CODEC_BWT;
options.target_block_bytes = UINT64_C(32) << 20;
options.bwt_chunk_mb = 32;
options.thread_count = 4; /* Whole-file helpers only. */
```

| Field | Meaning |
| --- | --- |
| `codec` | Encoder selection: `QZIP_CODEC_BIT2`, `QZIP_CODEC_BWT` or `QZIP_CODEC_REFERENCE` |
| `target_block_bytes` | Automatic FASTQ batch target, measured as canonical FASTQ bytes including LF and `+` lines |
| `bwt_chunk_mb` | Internal BWT sub-block size: 16, 32 or 64 MiB; equivalent to Qzip's `-s` |
| `max_block_bytes` | Maximum raw batch bytes and encoded payload bytes |
| `max_record_bytes` | Maximum canonical FASTQ record size and input record limit |
| `reference` | Loaded reference index for reference-based encode/decode/deep validation |
| `model` | Optional encoder quality model; NULL selects the embedded universal model |
| `memory_limit_bytes` | Budget for each codec context and its reusable scratch storage; zero disables it |
| `thread_count` | Whole-file codec workers: 1..256; default 1; zero also selects 1 |

BIT2 and BWT are reference-free. Reference encoding requires
`codec = QZIP_CODEC_REFERENCE` and a resource loaded with
`qzip_refer_load(..., QZIP_REFER_ENCODE, ...)`. Decode and deep validation
need only a matching decode reference when the compressed metadata declares
reference encoding. They obtain codec/BWT settings from that metadata and do
not require a quality model. Shallow validation creates no decoder or cache.

`qzip_fastq_read_cache` fills reusable batches at complete-record boundaries.
A batch can exceed the target by the final complete record; the hard byte
limit still applies. Each `qzip_block_compress` call encodes the entire supplied
cache into exactly one block. Before a batch loop, call `qzip_block_create(&block, error)` once.
Pass `block` to `qzip_block_compress(ctx, cache, block, error)` on each iteration.
Compression, parsing and block reads grow its buffer only if necessary.
Destroy the block once after its last use. `qzip_write_records` also emits one DATA per
nonempty batch, including a 6 MiB batch followed by a separate 10 MiB batch.
Encoding may change sequence and quality bytes in place. After each nonempty
batch write, including a failed write, clear and refill the cache or destroy it. Contexts copy options at creation; later edits
to the original options do not reconfigure an existing context.

Current defaults remain BWT with a 16 MiB FASTQ target and a 16 MiB BWT
sub-block. The source Qzip dev uses a fixed 128 MiB cache target and a 64 MiB
BWT default; its cache byte counter also omits plus lines. These are separate
parameter policies, not different codec implementations.

## API entry points

The SDK guide groups the public functions by task and traces the encode,
decode, and validation workflows. [English](docs/SDK_EN.md) · [Chinese](docs/SDK_ZH.md)

The public C header is the checked-in source file [include/qzip.h](include/qzip.h);
it is present before building and is installed unchanged as `include/qzip.h`.
Use `#include <qzip.h>` for all C file, record, cache and block operations.
C++ callers can use the same header or choose `#include <qzip.hpp>` for the
optional RAII wrappers. No private or third-party headers are required.

| Operation | API |
| --- | --- |
| Whole-file conversion and verification | `qzip_compress_file`, `qzip_decompress_file`, `qzip_verify_file` |
| Byte streams | `qzip_qzip_open`, `qzip_read`, `qzip_write`, `qzip_finish`, `qzip_close` |
| Raw FASTQ cache streams | `qzip_fastq_open`, `qzip_fastq_read_cache`, `qzip_fastq_write_cache`, `qzip_fastq_close` |
| Independent gzip output per FASTQ batch | `qzip_cache_gzip` |
| Custom I/O | `qzip_qzip_open_io`, `qzip_fastq_open_io` |
| Individual FASTQ records | `qzip_read_record`, `qzip_write_record` |
| Record batches | `qzip_cache_*`, `qzip_read_records`, `qzip_write_records` |
| Memory block codecs | `qzip_ctx_*`, `qzip_block_compress`, `qzip_block_decompress` |
| Per-block encoding statistics | `QZIP_ENCODE_STATS`, `qzip_block_compress`, `qzip_block_get_info` |
| Block transfer and verification | `qzip_block_export`, `qzip_block_parse`, `qzip_block_verify` |
| Precompressed block archives | `qzip_read_block`, `qzip_write_block` |
| Member headers and totals | `qzip_member_info_init`, `qzip_get_member_info`, optional `QZIP_ENCODE_TIMESTAMP` |
| Structure-only member scan | `qzip_scan_member` followed by `qzip_next_member` |
| Reference indexes and quality models | `qzip_refer_*`, `qzip_model_*` |

See [examples/README.md](examples/README.md) for build and run commands.
The [C examples](examples/c/) cover whole-file and memory-block operations;
the [C++ examples](examples/cpp/) cover record reading and serialized blocks.
The C and C++ `pipeline_roundtrip` examples show explicit FASTQ cache / QZ block
loops for a future CLI wrapper. A small FASTQ input is included in
`examples/data/reads.fastq`.

## FASTQ fidelity

Strict mode is the default. It requires LF-terminated four-line records,
nonempty uppercase A/C/G/T/N sequences, matching quality lengths, ASCII
33–126 quality values and an unannotated `+` line. Read names can contain
UTF-8 bytes. Embedded CR, LF and NUL are rejected in record fields.

Select `QZIP_FIDELITY_NORMALIZE` explicitly to uppercase bases, map ambiguous
IUPAC bases to N, discard plus-line comments and convert CRLF input to LF.
These transformations change the original content.

Archives and exported blocks share the eight-byte, zero-padded `!qzip` magic.
Each member ends with an END record carrying its totals. Both readers and
writers can run on pipes. Use `qzip_qzip_open_fp` to borrow a `FILE *`.
A freshly opened reader can verify the entire stream with `qzip_verify_stream`.
See the archive format for member and record layouts. [English](docs/FORMAT_EN.md) · [Chinese](docs/FORMAT_ZH.md)

All operations return only after their requested work completes.
qzip_compress_file, qzip_decompress_file and qzip_verify_file use
options.thread_count codec workers when it is greater than one. Each worker
owns its context. At most that many cache/block tasks are in flight; the calling
thread performs transport I/O and consumes results in input order. Verification
reports describe the successfully verified prefix even on failure. All worker
threads are joined before the helper returns.

The default value of one processes blocks on the calling thread and creates no
worker threads. Zero also selects one. The thread count excludes the calling I/O thread when workers are used.
memory_limit_bytes applies to each context; queued caches/blocks and vendor
allocations are additional memory, so peak usage grows with worker count.

Stream/cache/block APIs never schedule workers. Applications can continue to
supply their own pools around independent contexts. Mutable handles require
caller synchronization; immutable models and references can be shared.

## Version ownership

`include/qzip.h` is the authoritative source for `QZIPLIB_VERSION_MAJOR`,
`QZIPLIB_VERSION_MINOR`, `QZIPLIB_VERSION_STAGE` and `QZIPLIB_ABI_VERSION`.
The runtime version string, CMake project version, shared-library version and
installed package metadata derive from those definitions.

During 0.x development, CMake package compatibility is declared within the
same minor release series. The shared-library ABI version is tracked separately.
When moving from 0.0.1, update versioned CMake requests to 0.1.0 and rebuild
and relink all consumers with matching ABI 2 headers and libraries. Use a
clean installation directory. The runtime names are `libqzip.so.2` on Linux,
`libqzip.2.dylib` on macOS and `libqzip-2.dll` on Windows. ABI 1 binaries
require their original library.

Use the full structure size with each initializer. The new member layout
includes `payload_bytes`, `version`, `modify_time`, `refer_id`, `refer_name`
and `refer_md5`. Block metadata uses `refer_md5` and includes `stats` even
when statistics collection is disabled. Existing QZ 1.1.1 files need no conversion.

On-disk QZ compatibility constants live in `src/format/qz_format.h`.
They describe the file layout independently of the SDK release version.
There is no version header under `src/core/`.

## Source layout and coding style

```text
include/qzip.h      Complete public C API and SDK version definitions
include/qzip.hpp    Optional header-only C++ wrappers
src/api/           Public defaults and encode/decode/validate whole-file loops
src/codec/         Context lifetime, operation preparation and public block operations
src/fastq/         Shared field-array cache, incremental parser and FASTQ transports
src/io/            File lifetime, member state, reader, writer and path transports
src/format/        Qzip member, DATA and END serialization
src/core/          Shared name, sequence and quality codecs
src/model/         Quality-model parsing and ownership
src/refer/         Reference index ownership
src/bwtindex/      BWA-derived indexing and reference utilities
src/internal/      Private declarations and legacy error/allocation bridge
external/          Bundled dependencies and their licenses
resource/          Universal model, also embedded in the library
tools/quality_evaluate/  Standalone C sampler that writes block measurements to CSV
tools/quality_complex/   Python complexity model fitter and training guides
cmake/             Dependency setup, installation and package exports
examples/c/        C99 whole-file and memory-block examples
examples/cpp/      C++17 record and serialized-block examples
examples/data/     FASTQ input for reproducible example runs
tests/             API contracts, installed consumers and compatibility checks
docs/              API, architecture, format and validation records
```

SDK code follows the existing `src/core/` C layout: four-space indentation,
function opening braces on a new line, separate statements and space between
logical steps. Cross-module private functions are explicitly named `qzip_internal_*` in source.
Static file-local helpers use descriptive names such as `qzip_encode_configure`.
Separate source function definitions with two blank lines. For functions without
a header declaration, use a Doxygen comment in the source following the header
style. The project `.clang-format` preserves the blank lines between definitions.
Bundled dependencies in `external/` use their upstream layouts.

## Build options

| CMake option | Default | Purpose |
| --- | --- | --- |
| `QZIPLIB_BUILD_SHARED` | ON | Build the shared library |
| `QZIPLIB_BUILD_STATIC` | ON | Build the static library |
| `QZIPLIB_BUILD_TESTS` | OFF | Build SDK regression tests |
| `QZIPLIB_BUILD_TOOLS` | OFF | Build `quality_order_block` and stage `complex_model.py` with `QZIPLIB_BUILD_STATIC=ON` |
| `QZIPLIB_BUILD_EXAMPLES` | ON standalone, OFF embedded | Build C/C++ examples |
| `QZIPLIB_ENABLE_THREAD_SANITIZER` | OFF | Enable TSan in a separate build |
| `QZIPLIB_ENABLE_SANITIZERS` | OFF | Enable ASan/UBSan with Clang or GCC |
| `QZIPLIB_DEPS_PROVIDER` | BUNDLED | Choose BUNDLED or SYSTEM dependencies |
| `QZIPLIB_DIST_DIR` | dist/platform-architecture | Destination of the explicit `dist` target |

The top-level [CMakeLists.txt](CMakeLists.txt) groups library variants, optional
tests/examples, dependency selection and sanitizer settings separately.
The `cmake/` modules handle version extraction, dependencies, symbol isolation,
library targets and installation. Module filenames use PascalCase.
[Library.cmake](cmake/Library.cmake) lists the SDK translation units.
[Qziplib.symbols](cmake/Qziplib.symbols) lists the public C exports. Tests keep
both lists aligned with the source files and public header.

Bundled dependency symbols use the private `qzip_vendor_` prefix to reduce
link conflicts in host applications. SYSTEM mode requires development packages
for zlib, bzip2, libdeflate and libsais, and uses their original symbols.
BUNDLED is the locally validated configuration.

## Documentation

- SDK workflows, public functions, and data ownership. [English](docs/SDK_EN.md) · [Chinese](docs/SDK_ZH.md)
- QZ stream layout and single-block archives. [English](docs/FORMAT_EN.md) · [Chinese](docs/FORMAT_ZH.md)
- Quality model schema and usage. [English](docs/MODELS_EN.md) · [Chinese](docs/MODELS_ZH.md)
- [CLI migration](docs/MIGRATION.md): Qzip parameter mapping, member loops and compatibility decisions.

## License

Qziplib retains the original project's GPLv3 [LICENSE](LICENSE), source
copyright notices and third-party licenses. This extraction does not change
the licensing terms.

For a unified, bundled install with static libraries and tools enabled, each
target directory includes `static.sha256`. It binds the public C header,
model, static libraries, sampler and Python fitter installed together. Check it from the SDK
root. See [parallel gzip output](docs/SDK_EN.md#parallel-fastq-gzip-output)
for independent, ordered FASTQ gzip members.
