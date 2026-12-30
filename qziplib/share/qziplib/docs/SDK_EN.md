# Qziplib SDK Guide

[Simplified Chinese](SDK_ZH.md)

Qziplib **0.1.0** reports C ABI version **2** and uses QZ archive format **1.1.1**.
When upgrading from 0.0.1, update versioned CMake requests to 0.1.0.
Install into a clean directory and rebuild and relink all C and C++ callers
with matching ABI 2 headers and libraries. ABI 1 binaries require their
original library. Existing QZ 1.1.1 archives need no conversion.
Use `refer_id`, `refer_name` and `refer_md5` in member metadata and
`refer_md5` in block metadata.

For file paths, use `qzip_compress_file`, `qzip_decompress_file`, or
`qzip_verify_file`. If you already have a writable batch of reads, pass it to
`qzip_write_records` to write a DATA block. To retain or transfer compressed
data independently, create a `qzip_block_t` and fill it with `qzip_block_compress`.
Use the `*_open_io` functions for pipes or custom storage.

**Contents**

- [1 Workflows](#1-workflows)
  - [1.1 Encode](#11-encode)
  - [1.2 Decode](#12-decode)
  - [1.3 Validate](#13-validate)
- [2 Configuration and FASTQ data](#2-configuration-and-fastq-data)
  - [2.1 Options and diagnostics](#21-options-and-diagnostics)
  - [2.2 FASTQ streams](#22-fastq-streams)
  - [2.3 Writable FASTQ caches](#23-writable-fastq-caches)
- [3 In-memory codecs and resources](#3-in-memory-codecs-and-resources)
  - [3.1 Codec contexts](#31-codec-contexts)
  - [3.2 Blocks and verification](#32-blocks-and-verification)
  - [3.3 Quality models and reference indexes](#33-quality-models-and-reference-indexes)
- [4 Archive I/O and whole-file operations](#4-archive-io-and-whole-file-operations)
  - [4.1 Opening archives and inspecting members](#41-opening-archives-and-inspecting-members)
  - [4.2 Reading and writing archive data](#42-reading-and-writing-archive-data)
  - [4.3 Member boundaries and cleanup](#43-member-boundaries-and-cleanup)
  - [4.4 File operations and stream verification](#44-file-operations-and-stream-verification)
- [5 C and C++ integration](#5-c-and-c-integration)
  - [5.1 SDK package layout](#51-sdk-package-layout)
  - [5.2 Use the SDK in your project](#52-use-the-sdk-in-your-project)
    - [5.2.1 C project](#521-c-project)
    - [5.2.2 C++ project](#522-c-project)
    - [5.2.3 Build and deploy](#523-build-and-deploy)
  - [5.3 Headers and C++ wrappers](#53-headers-and-c-wrappers)

# 1 Workflows

## 1.1 Encode

![Encoding workflow. Read FASTQ in batches, encode each batch into a block, write DATA in submission order, and write the final END after input reaches EOF.](image/encode_en.png)

`qzip_fastq_read_cache` reads through `io.read`. The parser
`qzip_internal_fastq_parser_feed` assembles four-line FASTQ records, and the
reader copies the names, sequences, and quality strings into the cache.
`qzip_compress_file` sends the parser-validated cache straight to the encoder
and writes the compressed streams with their encoder-generated MD5s.
`qzip_block_compress` checks caller-supplied batches against the context's
policy and limits. Both paths call `block_encode_process` through
`qzip_encode_core`. The encoder calculates MD5 digests of the original fields
before analyzing and compressing them. Sequence analysis marks the positions
of `N` bases in the quality data in place, and quality encoding preserves those
markers. Once encoding starts, clear the input cache before refilling it. The
destination block owns its compressed bytes.
[Whole-file encode](../src/api/encode.c) · [Block compression](../src/codec/encode.c) · [Core block processing](../src/core/block.c)

To manage batches yourself, fill a cache with `qzip_fastq_read_cache` or
`qzip_cache_append`. `qzip_write_records` compresses and writes batches using
a block retained by the writer. For a caller-owned block, call
`qzip_block_create(&block, error)` before the loop. Pass `block` to
`qzip_block_compress`, write each result with `qzip_write_block`, and
release the block with `qzip_block_destroy` after the loop.
[Batch writes](#42-reading-and-writing-archive-data) · [C pipeline example](../examples/c/pipeline_roundtrip.c)

## 1.2 Decode

![Decoding workflow. Read DATA in archive order, verify the compressed streams, decode into a staging cache, and write FASTQ after the block passes verification.](image/decode_en.png)

The archive reader validates the DATA header before reading its payload and
passes the parsed header to the decoder. `qzip_block_decompress` validates
the structure of a caller-supplied block. Both paths check the compressed
stream MD5s before calling `qzip_internal_decode_process`.
`block_decode_process` reconstructs the name
and quality fields before the sequence, which needs the `N` positions from the
quality stream. Once the reconstructed data passes the integrity and record
checks, `qzip_internal_cache_swap` transfers the staging buffers to the
destination cache. Use `qzip_read_block` to fill an existing block for each DATA record. With `qzip_read`, `qzip_read_record`, or
`qzip_read_records`, the reader owns the decoder context and cache.
[Whole-file decode](../src/api/decode.c) · [Block decompression](../src/codec/decode.c) · [Archive reads](../src/io/reader.c)

## 1.3 Validate

![Validation workflow. Check each DATA block at the requested level, count verified blocks, verify the totals in each END, and check for EOF after the final member.](image/validate_en.png)

The path and stream entry points both traverse members through
`qzip_verify_archive`. The reader checks each DATA block's structure.
`qzip_internal_verify_block` uses the parsed header to check the compressed
stream MD5s when requested. For decoded verification, `qzip_internal_decode_process` calls
`block_valid_process` to decode the fields and compare their original MD5
digests. The decoded records stay in the context's staging cache.
`qzip_block_verify` validates caller-supplied blocks and uses the same content checks. Archive verification also
checks the transition between members, the totals in each END, and the physical
end of the input after the final END.
[Archive verification](../src/api/validate.c) · [Block verification](../src/codec/validate.c)

# 2 Configuration and FASTQ data

## 2.1 Options and diagnostics

| Function | Usage |
| --- | --- |
| `qzip_version` | Get the linked library's version as a borrowed NUL-terminated string. Use it while the library remains loaded. |
| `qzip_abi_version` | Get the runtime C ABI version and compare it with the compile-time `QZIPLIB_ABI_VERSION`. |
| `qzip_error_init` | Initialize a caller-owned error structure with `sizeof(error)` before passing it to the SDK. |
| `qzip_status_string` | Get a printable English description of a status code. |
| `qzip_option_init` | Initialize defaults with `sizeof(options)` and check the return status before setting individual fields. |
| `qzip_io_init` | Initialize an I/O descriptor with `sizeof(io)` before setting `user_data`, callbacks, and flags. |

`qzip_status_t` is an `int32_t`. `QZIP_OK` (0) means success,
`QZIP_EOF` (1) marks a read boundary, and negative values report failures.
Handle these cases separately in read loops. Pass `NULL` for an optional
`error` argument to receive only the status. On failure, read `error.message`
and, for an I/O error, `error.system_errno`. Archive diagnostics use zero-based
member, block, and record indexes. The record index is relative to the member.

Initialize each structure containing `struct_size` with its matching
`*_init(&value, sizeof(value))` and keep reserved fields zero. ABI 2 requires
the full public type, including all of `qzip_block_info_t` even when statistics
are disabled. The SDK preserves the declared size and any extra trailing
storage. Invalid sizes clear `struct_size` when the supplied space holds the
size field. A null pointer or less than four bytes leaves storage untouched.
`qzip_option_init` returns `QZIP_EINVAL` for invalid arguments. Queries and
verification reject undersized metadata or reports. With an undersized
diagnostic buffer, use the return code.

| `qzip_option_t` field | Default | Usage |
| --- | --- | --- |
| `codec` | `QZIP_CODEC_BWT` | Select `QZIP_CODEC_BIT2`, `QZIP_CODEC_BWT`, or `QZIP_CODEC_REFERENCE` for sequence encoding. Decoders read this setting from the compressed metadata. |
| `fidelity` | `QZIP_FIDELITY_STRICT` | Select strict FASTQ validation or explicit normalization. |
| `target_block_bytes` | 64 MiB | Set the batch target for FASTQ readers and for QZ writers in byte or single-record mode. Encoding and FASTQ readers require a positive value at most `max_block_bytes`. |
| `max_block_bytes` | 256 MiB | Cap the canonical FASTQ size of a batch and the compressed payload size of a block independently. The limit also applies to caller-supplied batches. |
| `max_record_bytes` | 8 MiB | Cap one complete FASTQ record. Stream parsers count input bytes and caches count the canonical record bytes. |
| `bwt_chunk_mb` | 32 | Set the BWT sequence chunk size to 16, 32, or 64 MiB within a DATA block. Each sequence must be smaller than one chunk. |
| `memory_limit_bytes` | 512 MiB | Set the workspace budget for a codec context, including its staging area. Reference loading and building also accept this option through `limits`. A zero value selects an unlimited workspace budget. |
| `encode_flags` | 0 | Set `QZIP_ENCODE_STATS` on a block context to collect diagnostics or `QZIP_ENCODE_TIMESTAMP` on a QZ writer to timestamp each member. Combine them with bitwise OR. |
| `thread_count` | 1 | Set the number of workers for the three whole-file operations that take paths. Use 1 through 256. A zero value selects 1. |
| `reference`, `model` | `NULL` | Supply a reference index or quality model for the selected operation. |

Pass `NULL` for optional `options` to use defaults. Each handle or codec context
copies its configuration on creation. To apply new settings, create a new
handle or context. Automatic batching checks `target_block_bytes` after
appending a full record, so the last record can take a batch over the target.
Record and block limits generally report `QZIP_ELIMIT`. Allocation failures
report `QZIP_ENOMEM`.

Both `qzip_fastq_open_io` and `qzip_qzip_open_io` use
synchronous blocking callbacks. Provide `read` for a reader and `write` for a
writer. Sequential transports can omit `seek`, and `flush` is optional.
Callbacks return `QZIP_OK` or a negative status. Read and write callbacks set
the actual number of bytes transferred. A positive short transfer can be
followed by another callback. A read that returns `QZIP_OK` with zero bytes
signals EOF. A write with the same result causes `QZIP_EIO`.

Use the supplied buffer only for the duration of its callback. You can release
the descriptor after opening the handle. Keep the storage referenced by
`user_data` alive until the handle closes. With `QZIP_IO_OWN`, supply a
`close` callback so the SDK can call it once for a successfully opened handle.
On open failure, the caller cleans up the transport. A QZ reader may already
have consumed part of the first member header.

## 2.2 FASTQ streams

| Function | Usage |
| --- | --- |
| `qzip_fastq_open` | Open a path with `"rb"` for reading or `"wb"` to create or truncate a file. The `.gz` and `.bz2` suffixes select the transport wrapper. |
| `qzip_fastq_open_io` | Read FASTQ bytes through the caller's `read` callback or send them to `write`. Add any transport wrapper in the callback implementation. |
| `qzip_fastq_read_cache` | Clear the destination cache and fill it with the next batch of complete records. `QZIP_OK` returns a nonempty batch. `QZIP_EOF` returns an empty batch. |
| `qzip_fastq_write_cache` | Borrow the cache and write each record as name, sequence, `+`, and quality, with LF after each field. The caller can reuse the batch after the call returns. |
| `qzip_fastq_close` | Flush a writer, release the handle, and close any SDK-owned transport. Check the return status for flush or close failures. |
| `qzip_fastq_abort` | Release the handle, parsing buffers, and any SDK-owned transport on an error path. |

The batch target, hard limit and `qzip_cache_bytes` count all four canonical
lines, including `+\n`. The standalone sampler uses the same rule.
Decoders follow the DATA headers stored in each archive.

A reader pulls bytes into a 64 KiB buffer. The parser
keeps partial lines across callbacks. Each line has a reusable buffer that
starts with a 256-byte allocation target, grows as needed, and is capped by the
configured record limit. At the fourth LF, the parser checks the record and
applies the configured normalization. The reader then copies the three fields
into the destination cache. If the next record would take a nonempty cache over
`max_block_bytes`, the parser holds it for the next batch. A record that cannot
fit in an empty cache causes an error. A parse, transport, or append failure can
leave records already appended in the cache. Later reads return the saved
error. Closing a reader releases its buffers and closes the transport if owned.

Byte-stream input requires four LF-terminated lines per
record, including the quality line at the end of the input. In strict mode
the name starts with `@` and has at least two bytes, the sequence is nonempty
and uses uppercase A, C, G, T, or N, and the third line is exactly `+`.
The quality string must match the sequence length and use ASCII bytes 33
through 126. All four fields exclude embedded CR, LF, and NUL. With
`QZIP_FIDELITY_NORMALIZE`, the stream accepts CRLF and normalizes line
endings to LF. The parser uppercases bases, maps IUPAC symbols outside A,
C, G, and T to N, and discards comments on the third line. It preserves
names and quality values. Archive readers report `QZIP_FIDELITY_UNKNOWN`
in member metadata.

The writer serializes each field and its line ending directly
through the synchronous callback. Reuse the cache after the
batch is written. Check `qzip_fastq_close` because the transport may have
buffered bytes. A write failure can leave a partial output in the transport.
[FASTQ stream implementation](../src/fastq/stream.c) · [Incremental parser](../src/fastq/parser.c)

## 2.3 Writable FASTQ caches

| Function | Usage |
| --- | --- |
| `qzip_cache_create` | Create an empty cache with a copy of the fidelity policy and limits. The caller owns the handle and the SDK manages the three columns. |
| `qzip_cache_reserve` | Reserve at least `records` slots in each column. The record count stays the same. |
| `qzip_cache_append` | Validate and copy a `qzip_record_t`, apply the configured normalization, and update record and byte counts. The caller can release the source fields after the call returns. |
| `qzip_cache_get` | Borrow a record by its zero-based index. All four returned fields exclude LF, and the third field is `+`. |
| `qzip_cache_count` | Return the number of complete records. Empty and consumed batches return zero. |
| `qzip_cache_bytes` | Return the number of bytes in canonical FASTQ output, including all four line endings. Empty and consumed batches return zero. |
| `qzip_cache_clear` | Reset record and byte counts and clear the consumed state. Keep the allocated slots and buffers for reuse. |
| `qzip_cache_destroy` | Release the cache, its slot arrays, and its field buffers. Accepts `NULL`. |

A `qzip_record_t` contains four borrowed
`qzip_string_t` views with explicit byte lengths. Include the `@` and `+`
markers in their respective fields. The lengths exclude LF and a trailing
NUL. On append, the cache owns copies of the name, sequence, and quality
fields, each ending in LF and then NUL. Serialization writes the third line
as `+\n`.

This C99 example replaces the cache contents with one 12-byte FASTQ record.

```c
#include <qzip.h>

qzip_status_t fill_example(qzip_cache_t *cache, qzip_error_t *error)
{
    const qzip_record_t record = {{"@r1", 3}, {"AC", 2}, {"+", 1}, {"II", 2}};

    qzip_cache_clear(cache);
    return qzip_cache_append(cache, &record, error);
}
```

A shared slot allocation holds the three column arrays. The slots and field buffers grow independently.
Slot arrays typically start at 64 entries per column. The implementation
doubles the capacity or grows to the requested size if larger, subject to
`max_block_bytes` and platform limits. Field buffers grow to the required
size and reuse capacity when sufficient. If allocation fails partway through,
the cache owns any storage it already acquired. Reacquire pointers after any
operation that can grow the cache. Use borrowed fields before an append,
in-place encode, clear, replacement, or destroy. Copy any record you need to
keep beyond that point. [Cache implementation](../src/fastq/cache.c)

# 3 In-memory codecs and resources

## 3.1 Codec contexts

| Function | Usage |
| --- | --- |
| `qzip_ctx_create` | Create a reusable context. It copies options and retains references to supplied models and indexes. Codec workspaces are allocated on demand. |
| `qzip_ctx_reset` | Release codec workspaces and the staging cache so the context can allocate them again when needed. The context retains its options and resource references. |
| `qzip_ctx_destroy` | Release the context, its workspaces, and its resource references. The caller can continue using blocks and output caches already handed back by the SDK. |
| `qzip_block_compress` | Encode a nonempty writable cache, processing sequence and quality data in place. Pass a created block as `out`. Success replaces its contents and retains its capacity. Failure preserves the previous block. |
| `qzip_block_decompress` | Borrow a block and replace the destination cache with decoded records on success. If the call fails, the caller can still use the previous contents of the destination cache. |

Set `options.encode_flags |= QZIP_ENCODE_STATS` before creating the context.
After `qzip_block_compress` succeeds, call `qzip_block_info_init(&info, sizeof(info))`
and `qzip_block_get_info` to read `info.stats`. Statistics are zero when disabled
or when the block was read or parsed. They are never stored in the archive.

Give each outstanding task its own block. The block
owns the `name_field_count` entries of `name_fields` until the block is
cleared, replaced or destroyed. A worker can immediately reuse its context and input cache.
Each field records its method ID and encoded length, excluding directory
entries. `original_bytes` and `encoded_bytes` use the three `QZIP_STREAM_*`
indexes. Raw counts include LF and omit the plus line. `map_ratio` is the
aligned fraction, or −1 outside reference encoding. `quality_method` is
1 for constant, 2 for RLE/Huffman, 3 for PPM or 4 for range coding.
`ppm_order` is zero unless method 3 was used.

The first encode initializes the core encoder and
prepares the quality model. For each batch, the SDK checks that the records,
column totals, and sizes meet the input requirements before modifying the
cache in place. It writes three compressed streams into context-owned buffers
and grows them as needed. A BWT/BCM stream can exceed the initial size estimate.
The encoder marks the cache as consumed when core encoding begins. Clear it
before refilling it, even if encoding or output allocation fails. Read any
record and byte totals you need before submission. Destroy the reusable block after the final batch.

For decoding, the staging cache reserves `record_number` slots from
the block header. Each slot reserves space for each column's maximum line
length in the entire block, plus one NUL byte. A single long read can therefore
increase the temporary allocation for an entire column. The decoder copies
the three compressed payloads into reusable stream buffers and reconstructs
the records in the staging cache. After checking the compressed and decoded
data and applying the stricter record and block limits of the context and
destination, the SDK swaps the underlying storage. The destination receives
the verified batch, and the context can reuse the destination's old storage.
Read the new batch, write it as FASTQ, or use the same cache for the next
block. A change in codec or BWT chunk size causes the context to rebuild its
decoder workspace.
[Encode implementation](../src/codec/encode.c) · [Decode implementation](../src/codec/decode.c)

The decoder workspace and staging cache share the
`memory_limit_bytes` budget. When estimating total process memory, also count
public caches, independent blocks, FASTQ I/O buffers, serialized output, and
third-party allocations. Synchronize concurrent access to any mutable context,
cache, or file handle. Threads may share blocks for reading. Finish all reads,
including through borrowed stream views, before reusing a block. Each in-flight encode
needs its own output block. Models and reference indexes can be shared.

## 3.2 Blocks and verification

| Function | Usage |
| --- | --- |
| `qzip_block_create` | Create an empty block. Its payload buffer is allocated on demand. |
| `qzip_block_reserve` | Optionally preallocate bytes for the DATA header and payload. Growth preserves content and invalidates borrowed views. |
| `qzip_block_clear` | Discard the content and borrowed views, retaining capacity. Filling the block again also replaces its previous contents. |
| `qzip_block_info_init` | Initialize the destination structure for `qzip_block_get_info`. |
| `qzip_verify_report_init` | Initialize a verification report or reset it before collecting statistics for another set of blocks. |
| `qzip_block_get_info` | Copy metadata such as codec, record count, and encoded and decoded byte counts. `encoded_bytes` includes the 512-byte DATA header. `refer_md5` holds the MD5 of the packed reference (`.pac`) or all zeros for reference-free codecs. |
| `qzip_block_get_stream` | Borrow the compressed bytes and length for `QZIP_STREAM_NAME`, `QZIP_STREAM_SEQUENCE`, or `QZIP_STREAM_QUALITY`. |
| `qzip_block_export` | Query the required size with `buffer = NULL`, then supply a caller-owned buffer and capacity to export a complete archive with one member and one DATA block. |
| `qzip_block_parse` | Parse a complete byte sequence containing exactly one member, one DATA block, and a final END. Check bounds, limits, and compressed checksums before copying DATA into a caller-owned block. |
| `qzip_block_verify` | Verify a block at the level selected by `flags` and count it in the optional report on success. For structure or compressed verification, pass `ctx = NULL` to use default limits. |
| `qzip_block_destroy` | Release the block and its payload. Borrowed stream views expire with the block. Accepts `NULL`. |

`qzip_block_get_stream` returns a read-only view of one compressed column.
Use `qzip_block_export` to produce the member header and END that
`qzip_block_parse` expects. The caller allocates and frees the export buffer.
If capacity is too small, export returns `QZIP_ELIMIT` and writes the
required size through `size`. After a successful parse, the caller can
release the input buffer. [Archive layout](FORMAT_EN.md)

| Verification flag | Checks |
| --- | --- |
| `QZIP_VERIFY_STRUCTURE` | Check DATA fields, lengths, bounds, and configured limits. |
| `QZIP_VERIFY_COMPRESSED` | Check the structure and compare MD5 digests of the compressed name, sequence, and quality streams. |
| `QZIP_VERIFY_DECODED` | Check the structure and compressed streams, decode the block, and compare MD5 digests of the three reconstructed columns. |

Select at least one flag. Combine flags with bitwise OR. Decoded verification
requires `ctx` and uses its limits and reference settings. Structure and
compressed verification can run without a local reference. QZ uses MD5 for
format compatibility and data integrity checks.

## 3.3 Quality models and reference indexes

| Function | Usage |
| --- | --- |
| `qzip_model_load` | Pass `NULL` for the embedded universal model or supply the path to a custom model file. The caller owns a reference on success. |
| `qzip_model_retain` | Acquire another reference to an immutable model. |
| `qzip_model_release` | Release a model reference. The final release frees the model. |
| `qzip_refer_build` | Build `.pac`, `.bwt`, and `.sa` files using the FASTA path as the prefix. Run builds for the same prefix serially. |
| `qzip_refer_load` | Load an index by prefix. `QZIP_REFER_ENCODE` loads all three index files, and `QZIP_REFER_DECODE` loads `.pac`. |
| `qzip_refer_get_md5` | Copy the packed reference's MD5 digest into a caller-supplied 16-byte buffer. |
| `qzip_refer_retain` | Acquire another reference to an immutable index. |
| `qzip_refer_release` | Release an index reference. The final release frees the index. |

With `options.model = NULL`, the encoder loads the embedded universal model
derived from `resource/universal.txt` when needed. For a custom model, pass
its file path to `qzip_model_load` and assign the resulting handle to
`options.model`. Quality decoding uses the parameters recorded in the
block. [Model format and examples](MODELS_EN.md)

For reference-based encoding, load the index with `QZIP_REFER_ENCODE`, set
`options.codec = QZIP_CODEC_REFERENCE`, and supply `options.reference`.
BIT2 and BWT can encode without a reference index. For reference-based decoding
and decoded verification, load the matching `.pac` with `QZIP_REFER_DECODE`
and set `options.reference`. The codec and BWT parameters come from the
compressed metadata. The decoder matches the packed reference by MD5 and
returns `QZIP_EREFERENCE` if the reference is missing or mismatched.

For a reference built from `ref.fa`, load the prefix `ref.fa` to use
`ref.fa.pac`, `ref.fa.bwt`, and `ref.fa.sa`. A build rejects existing index
paths, and a failed build can leave partial index files.

Options borrow resource pointers. Keep the resources alive until the codec
context or archive handle has been created, then release the caller's
references as needed. For synchronous whole-file operations, keep them alive
until the call returns. Multiple independent contexts can share loaded
models and indexes. Their reference counts are atomic.

# 4 Archive I/O and whole-file operations

## 4.1 Opening archives and inspecting members

A `qzip_file_t` processes one or more members in order. Each member contains
a header, zero or more DATA blocks, and an END. The first member of a new
writer defaults to `data.fastq` and can be named before writing. The writer
emits the header with the first DATA block or when ending an empty member.
Opening a reader consumes the first member header. [QZ file format](FORMAT_EN.md)

| Function | Usage |
| --- | --- |
| `qzip_qzip_open` | Open a QZ path with `"rb"` for reading or `"wb"` to create or truncate an output. |
| `qzip_qzip_open_io` | Read or write QZ through the caller's synchronous callbacks, including over pipes. Use `QZIP_IO_OWN` to transfer responsibility for closing the transport. |
| `qzip_qzip_open_fp` | Borrow a `FILE *` at its current position. It can represent standard input, standard output, or a pipe. The caller closes the stream after releasing the SDK handle. |
| `qzip_member_info_init` | Initialize the destination structure for member information. |
| `qzip_get_member_info` | Copy the name, codec, four version bytes, Unix time and running totals. Reference details include the registry ID `refer_id` (zero if unspecified), basename `refer_name` and MD5 of the `.pac` file `refer_md5`. Reading END resolves the final totals. |

A writer with `QZIP_ENCODE_TIMESTAMP` records the current Unix time when
starting each member, including empty members. The source file's filesystem
timestamp is independent. The default is zero for reproducible output.
Readers report the actual timestamp stored in the archive.

For a quick inventory, call `qzip_scan_member` on a fresh member. It reads
sequentially with a 64 KiB buffer, validates DATA headers and END totals,
and reports truncation. No reference index is needed. On `QZIP_OK`, read
`block_count`, `decoded_bytes` and `payload_bytes` with `qzip_get_member_info`. Payload bytes exclude the member, DATA and END headers.
Call `qzip_next_member` to start the next member or confirm final EOF.
A scan skips payload checksums. For integrity checks use `qzip_verify_stream`
on a freshly opened archive with `QZIP_VERIFY_COMPRESSED` or `QZIP_VERIFY_DECODED`.

## 4.2 Reading and writing archive data

| Access mode | Read | Write | Data handling |
| --- | --- | --- | --- |
| FASTQ bytes | `qzip_read` | `qzip_write` | The reader serializes the decoded cache and copies as much as the destination can hold, saving the rest for later reads. The writer parses bytes incrementally so each call can supply part of a record. |
| Single records | `qzip_read_record` | `qzip_write_record` | The reader returns a borrowed view. The writer copies records into batches, so the caller can reuse the original fields after the call. |
| Batches | `qzip_read_records` | `qzip_write_records` | The reader copies records into a caller-owned cache. Each successful write of a nonempty batch consumes its records and writes one DATA block. |
| Compressed blocks | `qzip_read_block` | `qzip_write_block` | The reader fills a created block and checks structure and compressed MD5. EOF and read errors leave the block empty. The writer borrows the block, checks its compressed MD5, codec configuration, and reference identifier, and writes DATA. |
| Member scan | `qzip_scan_member` | — | Consume one member through END, including an empty member. |

Choose one data access mode per member. Attempting to change modes within a
member returns `QZIP_ESTATE`. The byte count reports progress even if the
operation fails. A zero-capacity read on a valid reader returns zero bytes.
Use a borrowed record view before the next read, member change, or close.

Each batch read clears the destination cache and copies up to `max_records`
records, potentially across multiple DATA blocks. If the member ends after
records have been copied, the call returns `QZIP_OK`. The next empty read
returns `QZIP_EOF`. A failure can leave a partial batch. If an append exceeds
the destination cache limit, the reader has already consumed the record that
failed to fit. Configure sufficient capacity before reading.

Byte and single-record writes build batches in an SDK cache. They emit a block
when the batch reaches its target or when adding the next record would exceed
the hard limit. With batch writes, the caller sets the boundaries. For example,
separate writes of 6 MiB and 10 MiB produce two DATA blocks. Submitting a
nonempty cache to `qzip_write_records` consumes the batch and invalidates its
borrowed views. Clear and refill the cache before reuse, including after a
handle-state, encoding, or write failure. An empty batch emits zero DATA
blocks. Copy any records you need to keep before submitting the batch.

## 4.3 Member boundaries and cleanup

| Function | Usage |
| --- | --- |
| `qzip_begin_member` | Pass a NUL-terminated name of 1 through 127 bytes. It names the first empty member or, after ending the previous member, writes its END with `MORE_MEMBERS` and starts the next member. |
| `qzip_end_member` | Complete the current member's DATA blocks and save the pending END totals. Finish the last FASTQ record first in byte mode, or the call returns `QZIP_ETRUNCATED`. |
| `qzip_next_member` | Call after reading the current member. `QZIP_OK` means the next header was read. `QZIP_EOF` confirms the final END and physical EOF. |
| `qzip_flush` | Compress buffered complete records and flush the underlying output. Incomplete FASTQ records and a pending END are handled by subsequent operations. |
| `qzip_finish` | Finalize the active member, write the final END, and flush the output. The caller retains the handle and can call finish again safely. |
| `qzip_close` | Finish a writer and close any SDK-owned transport. The call releases the handle even if it reports a failure. |
| `qzip_abort` | Release the handle and close any SDK-owned transport immediately. A partial archive already written to a path stays there. |

Open the writer and write in the selected access mode. To start
another member, call `qzip_end_member` followed by `qzip_begin_member`. Use
the same codec and reference settings for all members. Check
`qzip_close` to confirm that the final END and buffered output were written.
This C99 function writes an existing nonempty batch to a single member. The
batch remains usable if opening the output fails. After submission, the
caller is responsible for clearing or destroying the cache.

```c
#include <qzip.h>

qzip_status_t save_batch(const char *path, qzip_cache_t *batch,
    const qzip_option_t *options, qzip_error_t *error)
{
    qzip_file_t *writer = NULL;
    qzip_status_t status = qzip_qzip_open(path, "wb", options, &writer, error);
    if (status != QZIP_OK)
        return status;

    status = qzip_write_records(writer, batch, error);
    if (status != QZIP_OK) {
        qzip_abort(writer);
        return status;
    }
    return qzip_close(writer, error);
}
```

After a data read returns `QZIP_EOF`, call `qzip_next_member`.
On `QZIP_OK`, inspect the new member and select its access mode. Attempting
to advance with unread bytes, records, or DATA blocks returns `QZIP_ESTATE`.
Use `qzip_next_member` to confirm archive EOF. Close the reader to stop
reading, or use archive verification on a fresh reader to check the entire
input. [Member traversal example](../examples/c/stream_recompress.c)

## 4.4 File operations and stream verification

| Function | Input and output | Completion |
| --- | --- | --- |
| `qzip_compress_file` | Read a FASTQ path and create a single-member QZ archive. The member name comes from the input filename. | Read the entire input, write DATA in order, and close the output. |
| `qzip_decompress_file` | Read a single-member QZ archive and create a FASTQ file. | Write the reconstructed reads, confirm final END and physical EOF, and close the output. If a second member is present, the call returns `QZIP_EUNSUPPORTED`. Use the member reader loop for multi-member archives. |
| `qzip_verify_file` | Read a QZ path with verification flags and return a status and optional report. | Check all members, the final END, and physical EOF, then close the handle. |
| `qzip_verify_stream` | Verify a freshly opened QZ reader with the selected flags and return a status and optional report. | Verify the entire stream on the calling thread. The caller closes the reader. |

Both path-based conversion functions require an unused output path. If conversion
fails, they remove the file created by that call. FASTQ paths can end in
`.gz` or `.bz2`. QZ paths are read and written as archive bytes.

The three whole-file operations that take paths use `options.thread_count`.
With 1, the calling thread does the work. With 2 through 256, each worker
that encodes, decodes, or verifies decoded data owns a context. The number of
jobs in flight is bounded by the worker count. The calling thread reads input
in order and retrieves results in submission order for writing or counting.
After consuming a result, the scheduler clears the slot and retains its block
and cache storage for the next batch. If a later read fails, the SDK processes earlier submissions first
so results and error positions follow input order. The call waits for all
workers to exit before returning. Workspace use can grow with parallelism.
Other block and stream APIs run synchronously on the calling thread.
[Whole-file task scheduling](../src/api/pipeline.c)

Initialize a verification report with
`qzip_verify_report_init`. The archive and stream verification functions
replace its contents. Verification of individual blocks adds counts on
success. On archive failure, `blocks_checked`, `records_checked`, and
`bytes_checked` describe the successfully verified prefix. The byte count
includes the DATA headers and compressed payloads. `members_checked` counts
members whose verification has started, including a member that later fails.
When a block passes or the archive passes verification, `checked_flags`
records the selected flags and the implicit `QZIP_VERIFY_STRUCTURE`.
Pass `NULL` when you only need the status.

If a DATA block fails to read, decode, or verify, the
diagnostic points to that block and its first record. An END totals error
points to the next block and record indexes within the current member.
A missing or incomplete member header points to block 0 and record 0 of the
expected member. For callback or `FILE *` input, use the matching
`qzip_qzip_open_*` function before passing the reader to
`qzip_verify_stream`.

# 5 C and C++ integration

## 5.1 SDK package layout

Download `qziplib-<version>.tar.gz` from GitHub Releases or extract it from the
`qziplib-<version>` artifact of a successful **Build Private** run. The archive
root contains the project README. One copy of the public headers serves all
six platform and architecture combinations. [Qziplib Releases](https://github.com/NGDC-GSA/Qziplib/releases)

```text
qziplib-<version>/
├── README.md        Project overview
├── examples/        C/C++ programs, sample data and build instructions
├── include/
│   ├── qzip.h
│   └── qzip.hpp
├── lib/
│   ├── cmake/Qziplib/
│   │   ├── QziplibConfig.cmake
│   │   └── QziplibConfigVersion.cmake
│   ├── linux/
│   │   ├── amd64/     libqzip.a, libqzip.so*
│   │   └── arm64/     libqzip.a, libqzip.so*
│   ├── macos/
│   │   ├── amd64/     libqzip.a, libqzip*.dylib
│   │   └── arm64/     libqzip.a, libqzip*.dylib
│   └── windows/
│       ├── amd64/     libqzip.a, libqzip.dll.a, libqzip-2.dll
│       └── arm64/     libqzip.a, libqzip.dll.a, libqzip-2.dll
└── share/qziplib/
    ├── docs/
    ├── resource/
    └── licenses/
```

**Build Private** packages the sampler, the Python fitter, both guides and a
`static.sha256` manifest for all six targets. The Linux amd64 directory illustrates the layout.

```text
lib/linux/amd64/
├── cmake/Qziplib/
│   ├── QziplibTarget.cmake
│   ├── QziplibTargets.cmake
│   └── QziplibTargets-release.cmake
├── libqzip.a
├── libqzip.so -> libqzip.so.2
├── libqzip.so.2 -> libqzip.so.<version>
├── libqzip.so.<version>
├── pkgconfig/qzip.pc
├── qziplib/
│   ├── libqzip_vendor_bz2.a
│   ├── libqzip_vendor_deflate.a
│   ├── libqzip_vendor_sais.a
│   └── libqzip_vendor_z.a
├── static.sha256
└── tools/
    ├── quality_order_block
    ├── complex_model.py
    ├── quality_model/
    ├── README_EN.md
    └── README_ZH.md
```

On Windows the sampler is named `quality_order_block.exe`. Keep `quality_model/`
beside `complex_model.py` and use Python 3.9+ to run it.

The ABI 2 runtime names are `libqzip.so.2` on Linux
and `libqzip.2.dylib` on macOS. Preserve their symbolic links when deploying.
On Windows, link with `libqzip.dll.a` and deploy `libqzip-2.dll`.

## 5.2 Use the SDK in your project

Add the extracted SDK root to `CMAKE_PREFIX_PATH`.
`find_package(Qziplib 0.1.0 CONFIG REQUIRED)` uses the unified CMake entry point to
select libraries for the application's **target platform and compiler
architecture**. For cross-compilation, configure the target toolchain.
Use a separate build directory for each macOS target architecture.

### 5.2.1 C project

Save the following as `CMakeLists.txt` and `main.c`. The C project enables
`LANGUAGES C` and uses the SDK through `<qzip.h>`.

```cmake
cmake_minimum_required(VERSION 3.18)
project(MyApp LANGUAGES C)

find_package(Qziplib 0.1.0 CONFIG REQUIRED)
add_executable(my_app main.c)
target_compile_features(my_app PRIVATE c_std_99)

option(MY_APP_QZIPLIB_STATIC "Link the Qziplib static library" OFF)
if(MY_APP_QZIPLIB_STATIC)
    target_link_libraries(my_app PRIVATE Qziplib::Static)
else()
    target_link_libraries(my_app PRIVATE Qziplib::Qziplib)
endif()
```

```c
#include <stdio.h>
#include <qzip.h>

int main(void)
{
    puts(qzip_version());
    return 0;
}
```

### 5.2.2 C++ project

Save the following as `CMakeLists.txt` and `main.cpp`. A C++-only project
enables `LANGUAGES CXX` and sets C++17 on the application target to use
`<qzip.hpp>`. This example creates a reusable FASTQ cache with `qzip::Cache`
and checks its `qzip::Status`. The cache releases its handle when it goes out
of scope.

```cmake
cmake_minimum_required(VERSION 3.18)
project(MyApp LANGUAGES CXX)

find_package(Qziplib 0.1.0 CONFIG REQUIRED)
add_executable(my_app main.cpp)
target_compile_features(my_app PRIVATE cxx_std_17)

option(MY_APP_QZIPLIB_STATIC "Link the Qziplib static library" OFF)
if(MY_APP_QZIPLIB_STATIC)
    target_link_libraries(my_app PRIVATE Qziplib::Static)
else()
    target_link_libraries(my_app PRIVATE Qziplib::Qziplib)
endif()
```

```cpp
#include <iostream>
#include <qzip.hpp>

int main()
{
    qzip::Cache cache;
    const qzip::Status status = cache.Create();
    if (!status.ok()) {
        std::cerr << status.message() << '\n';
        return 1;
    }
    std::cout << qzip_version() << '\n';
    return 0;
}
```

### 5.2.3 Build and deploy

Extract the SDK archive in the selected example's project root, for example
with `tar -xzf qziplib-0.1.0.tar.gz`. These commands work for either project.
The shared build links `Qziplib::Qziplib` by default. Enable the example's
`MY_APP_QZIPLIB_STATIC` option to link `Qziplib::Static`. Both targets provide
the include path and their link dependencies.

```sh
# Shared Qziplib
cmake -S . -B build-shared "-DCMAKE_PREFIX_PATH=$PWD/qziplib-0.1.0"
cmake --build build-shared

# Static Qziplib
cmake -S . -B build-static "-DCMAKE_PREFIX_PATH=$PWD/qziplib-0.1.0" -DMY_APP_QZIPLIB_STATIC=ON
cmake --build build-static
```

The Windows binaries use LLVM-MinGW UCRT. With LLVM-MinGW and Ninja on PATH,
add `-G Ninja` to the configuration command and select the compiler for your
project language and target architecture.

| Windows target | C project | C++ project |
| --- | --- | --- |
| amd64 | `-DCMAKE_C_COMPILER=x86_64-w64-mingw32-clang` | `-DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++` |
| arm64 | `-DCMAKE_C_COMPILER=aarch64-w64-mingw32-clang` | `-DCMAKE_CXX_COMPILER=aarch64-w64-mingw32-clang++` |

For deployment with shared Qziplib, place the matching `libqzip-2.dll` beside
the executable. The DLL links winpthreads statically. When linking your own
application with `Qziplib::Static`, you can add `-DCMAKE_EXE_LINKER_FLAGS=-static`
to link the thread library into the executable as well.

For pkg-config, set `PKG_CONFIG_PATH` to the directory for the target.
The following command queries the build flags for Linux amd64.

```sh
PKG_CONFIG_PATH="$PWD/qziplib-0.1.0/lib/linux/amd64/pkgconfig" pkg-config --cflags --libs qzip
```

For static linkage, add `--static` to include private dependency flags and
configure the linker to select the static library.

## 5.3 Headers and C++ wrappers

Include `<qzip.h>` in C99 or C++ code. The installed CMake targets and static pkg-config metadata
carry the thread linkage requirements. With GCC or Clang, `QZIP_API` marks
public functions with default visibility on POSIX systems. The linker export
list limits the symbols exposed by the shared library. Windows builds use a
MinGW-compatible toolchain and DLL import and export annotations. C++
calls the public C functions through `extern "C"` linkage.
See the project `README.md` for build and integration. [Public C header](../include/qzip.h)

C++17 callers can use `<qzip.hpp>`. Move construction or move assignment
transfers ownership of `qzip::Cache`, `Context`, `Block`, `Fastq`, `File`,
`Model`, and `Reference`. `qzip::Status` provides `ok()`, `eof()`,
`code()`, and diagnostics. `Fastq` and `File` destructors use abort cleanup.
Call `Close()` explicitly when writing completes and check its status.
Calling `Create()`, `Open()`, or `Load()` on an existing wrapper releases
its old handle first. To keep both handles, use a second wrapper. Handle
exceptions inside C I/O callbacks and return a status to the SDK.
[C++ wrapper header](../include/qzip.hpp) · [C and C++ examples](../examples/README.md)

### Parallel FASTQ gzip output

Use `qzip_cache_gzip(cache, NULL, 0, &bound, &error)` on a nonempty, unconsumed
batch. Provide at least that many bytes on the second call. Only the returned
length is valid. The C++ equivalent is `Cache::Gzip`. Each call writes a complete
level-6 gzip member without changing the cache. Workers can use separate caches
and buffers, then concatenate results in order. Allow one temporary plain batch
and one compressor per active call, outside the codec context budget.
Skip empty batches. This API does not change QZ or the streaming path writer.
