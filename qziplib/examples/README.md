# Qziplib examples

These examples are SDK consumers. They include only `<qzip.h>` or the optional
C++17 `<qzip.hpp>` wrapper, and link to `Qziplib::Qziplib`.
The public headers are source files in `include/`; they are not generated.

## Build

### From a downloaded SDK

From the extracted `qziplib-<version>` directory, build the examples against
the libraries and headers in the SDK:

```sh
cmake -S examples -B build/examples -DCMAKE_BUILD_TYPE=Release
cmake --build build/examples --parallel 4
```

On Windows, configure with the LLVM-MinGW C and C++ compilers for the chosen
architecture. Add `lib/windows/<arch>` to `PATH` to run the examples with the
SDK DLLs. With a multi-config generator, build with `--config Release` and run
the executables from their `Release` subdirectories.

### From a source checkout

The C and C++ examples are built by default from the repository root.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
```

A C99 compiler builds the C examples; a C++17 compiler builds the C++ examples.
Examples call the SDK synchronously. The C file example sets options.thread_count
to four and uses the library's whole-file block workers. Cache/block/stream
examples run on the calling thread and can be adapted to caller-owned pools.

## C examples

| Source | What it demonstrates |
| --- | --- |
| [c/pipeline_roundtrip.c](c/pipeline_roundtrip.c) | Explicit FASTQ read-cache, block encode/decode and QZ block-write loops |
| [c/block_roundtrip.c](c/block_roundtrip.c) | Cache ownership, context creation, memory block compression, verification and decompression |
| [c/blolck_reference.c](c/blolck_reference.c) | Reference index construction and in-memory block compression, verification and decompression |
| [c/file_roundtrip.c](c/file_roundtrip.c) | Four-worker whole-file compression, decoded integrity verification and ordered FASTQ restoration |
| [c/stream_recompress.c](c/stream_recompress.c) | `qzip_qzip_open`, `qzip_read`, `qzip_write`, member EOF and explicit `qzip_close` |

```sh
./build/examples/c/qzip_c_block_roundtrip

# Convenience operations reject existing output paths. Use a fresh directory.
example_dir=$(mktemp -d)
./build/examples/c/qzip_c_file_roundtrip \
    examples/data/reads.fastq "$example_dir/reads.qz" "$example_dir/restored.fastq"
cmp examples/data/reads.fastq "$example_dir/restored.fastq"

# Recompress the decoded byte stream using the open/read/write interface.
./build/examples/c/qzip_c_stream_recompress "$example_dir/reads.qz" "$example_dir/recompressed.qz"
```

The C and C++ reference block examples compress one FASTQ record from the
bundled synthetic reference and print the restored record to stdout. They build
`.pac`, `.bwt` and `.sa` beside the FASTA and use only `.pac` for verification
and decompression. Copy the FASTA into a fresh directory for each run because
the index builder requires new output paths.

```sh
refer_dir=$(mktemp -d)
cp examples/data/reference.fa "$refer_dir/reference.fa"
./build/examples/c/qzip_c_blolck_reference "$refer_dir/reference.fa"
```

## C++ examples

| Source | What it demonstrates |
| --- | --- |
| [cpp/pipeline_roundtrip.cpp](cpp/pipeline_roundtrip.cpp) | The same batch/block loops using `qzip::Fastq`, cache, context and block owners |
| [cpp/block_roundtrip.cpp](cpp/block_roundtrip.cpp) | RAII ownership, single-block archive export/parse, block verification and decompression |
| [cpp/file_records.cpp](cpp/file_records.cpp) | Record views, member traversal, explicit close and FASTQ output |
| [cpp/blolck_reference.cpp](cpp/blolck_reference.cpp) | `qzip::Reference`, separate encode/decode contexts and in-memory reference block verification |
| [cpp/stream_recompress.cpp](cpp/stream_recompress.cpp) | `qzip::File` byte reads and writes, member traversal and explicit close |

```sh
./build/examples/cpp/qzip_cpp_block_roundtrip

# Read the archive created by the C file example above.
./build/examples/cpp/qzip_cpp_file_records "$example_dir/reads.qz" > "$example_dir/records.fastq"
cmp examples/data/reads.fastq "$example_dir/records.fastq"

./build/examples/cpp/qzip_cpp_file_records "$example_dir/recompressed.qz" > "$example_dir/recompressed.fastq"
cmp examples/data/reads.fastq "$example_dir/recompressed.fastq"

./build/examples/cpp/qzip_cpp_stream_recompress "$example_dir/reads.qz" "$example_dir/cpp-recompressed.qz"
./build/examples/cpp/qzip_cpp_file_records "$example_dir/cpp-recompressed.qz" > "$example_dir/cpp-recompressed.fastq"
cmp examples/data/reads.fastq "$example_dir/cpp-recompressed.fastq"

cpp_refer_dir=$(mktemp -d)
cp examples/data/reference.fa "$cpp_refer_dir/reference.fa"
./build/examples/cpp/qzip_cpp_blolck_reference "$cpp_refer_dir/reference.fa"
```

The C and C++ `block_roundtrip` examples print this restored record:

```text
@example:1
ACGTN
+
IIIII
```

The C++ examples choose exceptions to report application errors; the SDK APIs
return status objects and do not throw. The C examples use explicit status
checks and cleanup. Mutable contexts and caches can be retained and reused
for subsequent blocks.

Both stream recompression examples write the FASTQ bytes from all input members
into a single BIT2 output member. Failed stream writes may leave an incomplete
output file. Each whole-file convenience function removes its own newly
created output on failure.

## Cache/block pipeline examples

These examples show how a future Qzip CLI can call the SDK's core workflow.
They set public option fields before initialization and run synchronously.
Their low-level write opens create/truncate output paths; use fresh paths.

```sh
pipeline_dir=$(mktemp -d)
./build/examples/c/qzip_c_pipeline_roundtrip examples/data/reads.fastq \
    "$pipeline_dir/c.qz" "$pipeline_dir/c.fastq"
cmp examples/data/reads.fastq "$pipeline_dir/c.fastq"
./build/examples/cpp/qzip_cpp_pipeline_roundtrip examples/data/reads.fastq \
    "$pipeline_dir/cpp.qz" "$pipeline_dir/cpp.fastq"
cmp examples/data/reads.fastq "$pipeline_dir/cpp.fastq"
```

The C example performs deep file validation between its encode/decode loops;
the C++ example uses the output of deep block verification directly.
ABI 3 block reads, parsing and writes check structure only. Decoding or
deep verification checks compressed and decoded data once. When forwarding
external blocks without decoding, verify them with `QZIP_VERIFY_COMPRESSED`
before writing.

With ABI 3, pass the destination cache after the block to `qzip_block_verify`
and `Context::Verify`. Decoded verification returns records in that cache.
Read them before the next decode or deep verification. A failed decode clears
the records and keeps capacity for reuse. Shallow checks leave the cache intact.
