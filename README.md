QzipChunk
=========

A command-line tool for streaming FASTQ compression and QZ archive assembly.

**PROGRAM:** QzipChunk (`qchunk`)<br>
**VERSION:** 0.1.3<br>
**PLATFORMS:** Linux / macOS / Windows<br>
**ARCHITECTURES:** x86_64 (amd64) / arm64<br>
**AUTHOR:** Xiaolong Zhang · <xiaolongzhang2015@163.com>

**Contents**

- [1 Description](#1-description)
- [2 Quick Start](#2-quick-start)
  - [2.1 Create a local archive](#21-create-a-local-archive)
  - [2.2 Check the restored reads](#22-check-the-restored-reads)
  - [2.3 Transfer a gzip-compressed FASTQ file](#23-transfer-a-gzip-compressed-fastq-file)
- [3 Building](#3-building)
  - [3.1 Requirements](#31-requirements)
  - [3.2 Native builds](#32-native-builds)
    - [3.2.1 Linux and macOS](#321-linux-and-macos)
    - [3.2.2 Windows](#322-windows)
  - [3.3 Cross-compilation from macOS](#33-cross-compilation-from-macos)
    - [3.3.1 Linux with Zig 0.14.1](#331-linux-with-zig-0141)
    - [3.3.2 Windows with LLVM-MinGW UCRT 20250826](#332-windows-with-llvm-mingw-ucrt-20250826)
    - [3.3.3 macOS for a different architecture](#333-macos-for-a-different-architecture)
  - [3.4 Packaging](#34-packaging)
- [4 Command-Line Options](#4-command-line-options)
  - [4.1 encode](#41-encode)
    - [4.1.1 Block size](#411-block-size)
    - [4.1.2 Threads and memory](#412-threads-and-memory)
  - [4.2 merge](#42-merge)
  - [4.3 Diagnostics and exit status](#43-diagnostics-and-exit-status)
- [5 Input and Output](#5-input-and-output)
  - [5.1 FASTQ records](#51-fastq-records)
  - [5.2 Gzip input](#52-gzip-input)
  - [5.3 Numbered files](#53-numbered-files)
- [6 File Transfer](#6-file-transfer)
  - [6.1 Deliver chunks safely](#61-deliver-chunks-safely)
  - [6.2 Verify the manifest](#62-verify-the-manifest)
  - [6.3 Handle delays and failures](#63-handle-delays-and-failures)
- [7 Testing and Releases](#7-testing-and-releases)
  - [7.1 Regression tests](#71-regression-tests)
  - [7.2 Release workflow](#72-release-workflow)
- [8 Source Code](#8-source-code)

# 1. Description

QzipChunk splits a plain or gzip-compressed FASTQ file into independent QZ
archives at read boundaries. You can transfer the first chunk while the encoder
is still compressing the rest of the file.

| Command | What it does |
| --- | --- |
| `qchunk encode` | Compresses batches of complete FASTQ records in parallel. Each numbered file is a standalone QZ archive. |
| `qchunk merge` | Checks the numbered files in order and copies their compressed blocks into one QZ member without recompression. |

You can start `merge` before the first chunk arrives. Your transfer tool handles
file delivery, retries, and cancellation. Use the separate Qzip program to
validate or decode the finished archive.

# 2. Quick Start

Extract the release package for your platform and add its `bin/` directory to
`PATH`, or [build from source](#3-building) and add the build directory to
`PATH`. Run `qchunk --help` to check the installation.

Starting with v0.1.2, both Linux release packages contain a fully static
`qchunk` that runs without a system glibc installation. The macOS packages
require macOS 12 or later, and the Windows packages use the system UCRT.

## 2.1 Create a local archive

Run these commands in a fresh directory using a POSIX shell. The example creates
two reads and uses the same directory for encoding and merging.

```bash
printf '@read1\nACGTN\n+\nIIIII\n@read2\nTGCAN\n+\nHHHHH\n' > sample.fastq
qchunk encode -i sample.fastq -d chunks
qchunk merge -d chunks -o sample.qz
```

You should see `sample-00001.qz`, `sample-00002.qz`, and `manifest.json` in
`chunks/`. The first file contains both reads. The second marks the end of the
input. The merged archive is `sample.qz`.

## 2.2 Check the restored reads

If `qzip` is on your `PATH`, validate the archive and compare the decoded FASTQ
with the original. A successful `cmp` prints nothing.

```bash
qzip valid -i sample.qz
mkdir restored
qzip decode -i sample.qz -d restored
cmp sample.fastq restored/sample.fastq
```

## 2.3 Transfer a gzip-compressed FASTQ file

On the **receiver**, start the merge in a fresh directory. It waits for the
first numbered file.

```bash
qchunk merge -d recv -o reads.qz
```

On the **sender**, encode an existing `reads.fastq.gz` file with four workers
and the BIT2 sequence codec.

```bash
qchunk encode -i reads.fastq.gz -d send -t 4 -c bit2
```

Copy each numbered `.qz` file and `manifest.json` from `send/` to `recv/`.
Use a temporary name on the receiver and rename each file only after the copy
finishes. **Include the final numbered file even though it contains no reads.**
Without it, `merge` keeps waiting. See [File Transfer](#6-file-transfer) for
verification and recovery.

After the merge finishes, you can check the restored reads on a machine that
has both the original gzip file and the merged archive.

```bash
mkdir restored-reads
qzip decode -i reads.qz -d restored-reads
gzip -dc reads.fastq.gz | cmp - restored-reads/reads.fastq
```

# 3. Building

## 3.1 Requirements

QzipChunk v0.1.3 uses CMake 3.16 or later, a C99 compiler, POSIX threads, and
the bundled Qziplib 0.1.2 SDK (C ABI 3) in `qziplib/`. CMake detects the compiler target
and prints the SDK version and static library path. Qziplib and its compression
dependencies are linked statically. No separate Qziplib build or OpenSSL
installation is required.

When upgrading from an earlier ABI, use a fresh build directory to recompile
and relink with matching ABI 3 headers and libraries. Both `encode` and
`merge` stop if the SDK headers and linked library report different ABI
versions. Existing QZ 1.1.1 archives and numbered chunks need no conversion.

| Platform | Build tools | Runtime | Executable |
| --- | --- | --- | --- |
| Linux | GCC or Clang and glibc development files (including `libc.a` for static builds) | No shared libraries by default | `qchunk` |
| macOS | Apple Clang and the macOS SDK | macOS 12 or later for release packages | `qchunk` |
| Windows | LLVM-MinGW UCRT, winpthreads, and Ninja | UCRT | `qchunk.exe` |

All three platforms support amd64 and arm64. Native Linux builds link glibc
statically by default. The bundled SDK does not support musl. Use
`-DQCHUNK_LINUX_STATIC=OFF` for a local build with dynamic glibc. Its runtime
requirement depends on the toolchain and system libraries used at link time.
The [Zig build](#331-linux-with-zig-0141) targets glibc 2.34 on both architectures.

Windows builds link winpthreads statically and embed a UTF-8 application
manifest. The Windows SDK requires MinGW and does not support MSVC.

## 3.2 Native builds

Run CMake from the source root. Use a separate build directory for each target.

### 3.2.1 Linux and macOS

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/qchunk --help
export PATH="$PWD/build:$PATH"
```

### 3.2.2 Windows

Add LLVM-MinGW UCRT and Ninja to `PATH`. Run the following in PowerShell for
amd64. For arm64, replace `x86_64` with `aarch64` in both tool names.

```powershell
cmake -S . -B build-win -G Ninja -DCMAKE_C_COMPILER=x86_64-w64-mingw32-clang -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres
cmake --build build-win -j
.\build-win\qchunk.exe --help
```

## 3.3 Cross-compilation from macOS

These examples use Ninja and the target tools on `PATH`. For Linux and Windows
arm64 builds, set `QCHUNK_ARCH=aarch64` and choose a new build directory.

### 3.3.1 Linux with Zig 0.14.1

Zig supplies glibc import stubs only. Leave `QCHUNK_LINUX_STATIC=OFF` (the
default for this toolchain). The resulting executable links Qziplib statically
and requires glibc 2.34 or later at runtime. For a fully static executable,
use a Linux release package or a [native Linux build](#321-linux-and-macos).

```bash
cmake -S . -B build-linux-amd64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/linux-zig.cmake -DQCHUNK_ARCH=x86_64
cmake --build build-linux-amd64 --target package
```

### 3.3.2 Windows with LLVM-MinGW UCRT 20250826

```bash
cmake -S . -B build-windows-amd64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/windows-mingw.cmake -DQCHUNK_ARCH=x86_64
cmake --build build-windows-amd64 --target package
```

### 3.3.3 macOS for a different architecture

Select one architecture per build, either `arm64` or `x86_64`.

```bash
cmake -S . -B build-macos-arm64 -G Ninja -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build-macos-arm64 --target package
```

## 3.4 Packaging

Run `cmake --build build --target package` with your chosen build directory.
CPack creates `QzipChunk-<platform>-<arch>.tar.gz` on Linux and macOS or
`QzipChunk-windows-<arch>.zip` on Windows. Each package includes the executable
in `bin/`, this README, the Python manifest verifier, and license notices.

# 4. Command-Line Options

```text
qchunk <command> [options]
```

Use `qchunk --help` for the command list or `qchunk <command> --help` for
examples. Both commands create the last component of `--dir` if it is missing.
Its parent directory must already exist.

## 4.1 `encode`

```text
qchunk encode -i FILE -d DIR [-c CODEC] [-t INT] [-b INT]
```

| Option | Argument | Required | Default | Description |
| --- | --- | --- | --- | --- |
| `-i`, `--input` | FILE | Yes | — | One regular file containing plain or gzip-compressed FASTQ. |
| `-d`, `--dir` | DIR | Yes | — | Destination for numbered QZ files and `manifest.json`. |
| `-c`, `--codec` | CODEC | No | `bwt` | Sequence codec. Accepted values are `bit2` and `bwt` (lowercase). |
| `-t`, `--thread` | INT | No | `1` | Compression workers, from 1 to 128, plus one reader thread. |
| `-b`, `--block` | INT | No | `128` | Target uncompressed FASTQ size in MiB, from 32 to 2016 in multiples of 32. |
| `-h`, `--help` | — | No | — | Print help and exit. |

The default `--codec bwt` uses the Burrows–Wheeler transform. Use
`--codec bit2` for two-bit packing of A, C, G, and T. BIT2 stores the positions
of N bases in the quality stream. Both codecs preserve supported FASTQ records.

### 4.1.1 Block size

Use `-b 64` or `--block 64` to change the default of 128 MiB to 64 MiB.
The CLI uses 1 MB = 1 MiB (1,048,576 bytes).
The reader checks the size after each complete record. A record that crosses
the target stays in the current block, and the last block can be smaller.
The compressed file size depends on the reads.

### 4.1.2 Threads and memory

The encoder holds up to one FASTQ batch per worker plus one for the reader.
For example, `-t 4` allows up to five batches in memory. Each worker also has
its own compression workspace and output buffer. Reduce
`--thread` or `--block` if memory is limited. The SDK's 32 MiB BWT
sub-block size and 8 MiB record limit are independent of `--block`.

## 4.2 `merge`

```text
qchunk merge -d DIR -o FILE
```

| Option | Argument | Required | Description |
| --- | --- | --- | --- |
| `-d`, `--dir` | DIR | Yes | Directory containing chunks for one transfer. It may initially be empty. |
| `-o`, `--output` | FILE | Yes | Path for the new single-member QZ archive. Existing files are never overwritten. |
| `-h`, `--help` | — | No | Print help and exit. |

`merge` detects BIT2 or BWT from the first chunk and preserves that codec
without recompression. Every chunk, including the terminal chunk, must use
the same codec. Other codecs are rejected. Only `encode` accepts `--codec`.

## 4.3 Diagnostics and exit status

Help, progress, and errors go to standard error. Exit status `0` indicates
success. A nonzero status indicates invalid arguments, a processing error,
or cancellation.

# 5. Input and Output

## 5.1 FASTQ records

Both codecs use Qziplib's strict FASTQ mode. Each record must fit within
8 MiB and contain exactly four lines.
End every line with LF, including the last quality line. CRLF is rejected.

| Line | Field | Requirement |
| --- | --- | --- |
| 1 | Read name | Starts with `@` followed by at least one character. |
| 2 | Sequence | One or more uppercase bases from `A`, `C`, `G`, `T`, and `N`. |
| 3 | Separator | Exactly `+`. |
| 4 | Quality | One ASCII character per base, with values from 33 to 126. |

## 5.2 Gzip input

The encoder detects gzip by its header and decompresses it as it reads.
Concatenated gzip members are supported. A file named `*.gz` must have a valid
gzip header. Truncation or a CRC error stops encoding. The SDK may ignore
non-gzip bytes after the last valid member.

For gzip data without a `.gz` suffix, the encoder creates a temporary link so
the SDK can open the stream. Linux and macOS use a symbolic link in a private
temporary directory. Windows requires hard-link support and, if the input and
send directories are on different drives, write access to the input directory.

## 5.3 Numbered files

The input basename must fit in 127 UTF-8 bytes, including extensions. Each QZ
header retains this name. To form the filename prefix, `encode` removes a
trailing `.gz` and then a trailing `.fastq` or `.fq`. Numbers start at 1 and
use at least five digits.

For example, `reads.fastq.gz` with two DATA blocks produces the following files.

```text
send/
├── reads-00001.qz    Header | DATA 1 | END
├── reads-00002.qz    Header | DATA 2 | END
├── manifest.json
└── reads-00003.qz    Header | END
```

Workers may finish out of order. After all workers finish and the input closes
successfully, `encode` writes the manifest and then the terminal chunk. This
last file is a valid 1,536-byte QZ archive with no DATA block. For empty FASTQ
input, including a valid empty gzip stream, it is the only numbered file.

The merged `reads.qz` contains one header, both DATA blocks in input order, and
one END block with the combined totals.

# 6. File Transfer

## 6.1 Deliver chunks safely

1. Use separate send and receive directories for each transfer. The encoder
   refuses to start if it finds a numbered file or `manifest.json` in its directory.
2. Send each numbered file as soon as its final name appears. You can move
   completed files away while other workers run. Skip hidden `.qchunk.*.part` files.
3. Write each incoming file to a temporary path on the same file system as
   the receive directory. Close it before renaming it to the exact sender filename.
4. Deliver the terminal chunk and `manifest.json`. Keep all DATA files on the
   receiver until verification succeeds.

`merge` opens only the next expected file. Every chunk, including the terminal
chunk, must match the first chunk's member name, codec settings, reference ID,
reference name, and reference MD5 digest. Timestamps may differ.

Qziplib ABI 3 separates block I/O from checksum verification. Before appending
each DATA block, `merge` explicitly verifies the MD5 digests of the compressed
name, sequence, and quality streams without decoding them. Verification uses
the same size limits as the reader, including for blocks larger than 256 MiB.

`merge` also checks END totals and the physical end of each file.
It rejects truncated files, extra DATA blocks or members, trailing bytes, and
conflicting transfer prefixes. The final archive appears only after `merge`
reaches a valid terminal chunk in sequence.

## 6.2 Verify the manifest

**A successful merge alone cannot detect two valid chunks with swapped
filenames.** The checksums inside each file still match its contents.
Use a trusted copy of the sender's `manifest.json` to check which file belongs
at each position. Run the verifier with Python 3 from the source or package root. Replace
`recv` with the path to the complete receive directory.

```bash
python3 tools/verify_manifest.py recv
```

The manifest records the format version, original filename, DATA block count,
and total read count. Each entry lists the block number, filename, record
count, uncompressed FASTQ byte count, and SHA-256 digest of the complete
numbered file. The terminal chunk has no manifest entry. The verifier checks
the DATA files separately from `merge`, which does not read the manifest.

## 6.3 Handle delays and failures

| Symptom | Action |
| --- | --- |
| `waiting for chunk 00002` | Check that the exact filename is present. If all reads have arrived, check for the terminal chunk. There is no timeout. |
| The sender failed | Cancel the waiting receiver. Use Ctrl+C or SIGTERM on Linux and macOS, or Ctrl+C or Ctrl+Break in a Windows console. |
| A file already exists or prefixes conflict | Start the retry in fresh directories with a new output path. Completed files survive a failed run. |
| The verifier reports a SHA-256 mismatch | Check filenames and retransmit the affected files. If you already merged them, rebuild the archive from the verified files using a new output path. |

Cancellation takes effect after any active synchronous SDK call returns.

# 7. Testing and Releases

## 7.1 Regression tests

The optional CTest suite requires the `tests/` source directory and Python
3.8 or later. If your source copy omits `tests/`, leave `BUILD_TESTING` off
and use the [local round trip](#21-create-a-local-archive) to check the binary.

```bash
cmake -S . -B build-tests -DBUILD_TESTING=ON
cmake --build build-tests -j
(cd build-tests && ctest --output-on-failure)
```

The suite covers numbering, BIT2 and BWT round trips, mixed-codec rejection,
protocol checks, fault injection, and a 128 MiB input that exercises the
32 and 128 MiB block boundaries. Add `-LE large` to skip that case or
`-V` for detailed results. Fault injection is confined to the test executable.

Tests decode the merged archive with Qziplib. They also run Qzip validation
and decoding if `qzip` is on `PATH` or you configure CMake with
`-DQZIP_EXECUTABLE=/path/to/qzip`.

## 7.2 Release workflow

1. Update the version and date in [version.h](version.h). Keep the README
   version in sync with `QCHUNK_VERSION_STRING`.
2. Add a matching entry to [RELEASE.md](RELEASE.md) below the shared platform
   table, newest first. For version `1.2.3`, use the heading
   `## QzipChunk v1.2.3 (YYYY-MM-DD)` with the release date.
3. In GitHub Actions, select [Build, test and release](.github/workflows/build.yml),
   choose **Run workflow**, and select the branch. The workflow is manual and
   requires both `qziplib/` and `tests/`.

The workflow checks the release notes and builds all six platform and
architecture combinations. Each job runs CTest, packages the executable, checks
its architecture and version, and compares the decoded FASTQ byte for byte
with the input. Both Linux jobs reject a packaged `qchunk` if `readelf` finds
an ELF interpreter (`PT_INTERP`) or a shared library dependency (`DT_NEEDED`).
Failed test logs are available in `logs-<platform>-<arch>`.

After all jobs pass, the workflow verifies the package checksums and publishes
four tarballs and two ZIP files with release notes and SHA-256 digests.
A version such as `v1.2.3-rc.1` creates a prerelease. The workflow refuses
to overwrite a release or reuse a tag pointing to a different commit.

# 8. Source Code

| Files | Responsibility |
| --- | --- |
| `qchunk.c`, `params.c`, `chunk.c` | Command dispatch, argument parsing, paths, and numbering. |
| `encode.c`, `threadpool.c` | FASTQ reader, batch scheduling, and per-worker compression. |
| `output.c`, `manifest.c`, `sha256.c` | Temporary files, exclusive publication, ordered metadata, and file digests. |
| `merge.c` | Ordered delivery checks, archive validation, and assembly. |

The thread pool comes from Qzip and retains its license in
[threadpool.h](threadpool.h). The SHA-256 implementation is adapted from
musl's public-domain code.

See the [public C API](qziplib/include/qzip.h), [SDK guide](qziplib/share/qziplib/docs/SDK_EN.md),
and [QZ format specification](qziplib/share/qziplib/docs/FORMAT_EN.md) in the source tree.
