# QzipChunk Release Notes

Add new versions below the shared platform table, newest first. Use a
`## QzipChunk vMAJOR.MINOR.PATCH (YYYY-MM-DD)` heading matching
`QCHUNK_VERSION_STRING` in `version.h`. Use `###` headings inside each entry.
The workflow publishes the matching entry followed by the platform table,
build commit and SHA-256 checksums.

## Supported platforms

Download the archive for your operating system and processor. Extract it and
run `bin/qchunk` (`bin/qchunk.exe` on Windows). Each executable links Qziplib
statically. The archive also contains `README.md` and the optional Python
manifest verifier.

| Platform | Architecture | Archive | Runtime |
| --- | --- | --- | --- |
| Linux | amd64 | `QzipChunk-linux-amd64.tar.gz` | Fully static since v0.1.2 |
| Linux | arm64 | `QzipChunk-linux-arm64.tar.gz` | Fully static since v0.1.2 |
| macOS | amd64 (Intel) | `QzipChunk-macos-amd64.tar.gz` | macOS 12 or later |
| macOS | arm64 (Apple Silicon) | `QzipChunk-macos-arm64.tar.gz` | macOS 12 or later |
| Windows | amd64 | `QzipChunk-windows-amd64.zip` | UCRT |
| Windows | arm64 | `QzipChunk-windows-arm64.zip` | UCRT |

Linux packages through v0.1.1 require glibc 2.38 or later at runtime.

## QzipChunk v0.1.3 (2027-01-02)

### Qziplib SDK upgrade

- QzipChunk now bundles Qziplib 0.1.2 (C ABI 3). CMake requires at least
  version 0.1.2. Rebuild from source in a fresh build directory with matching
  headers and libraries. Existing QZ 1.1.1 archives and chunks need no conversion.
- Windows package checks now reject a runtime dependency on `libqzip-3.dll`
  to keep Qziplib statically linked.

### Merge integrity checks

- ABI 3 separates block I/O from MD5 verification. Before appending each DATA
  block, `qchunk merge` calls `qzip_block_verify` with `QZIP_VERIFY_COMPRESSED`
  to check the name, sequence, and quality streams without decoding them.
  A mismatch stops the merge, identifies the affected chunk, and removes
  the temporary output.
- Verification uses the reader's configured limits so valid blocks larger
  than the SDK default of 256 MiB still merge successfully.
- New regression tests cover damaged payloads, changes to each of the three
  compressed stream digests, and a block that exceeds 256 MiB by two bytes.

## QzipChunk v0.1.2 (2026-12-30)

### Linux builds

- The amd64 and arm64 release packages now include a fully static `qchunk`.
  Both run without a system glibc installation. The release workflow checks
  the packaged executable for an ELF interpreter and shared library dependencies
  before upload.
- Native Linux builds link glibc statically by default. Use
  `-DQCHUNK_LINUX_STATIC=OFF` to link it dynamically. The Zig 0.14.1
  cross-build uses dynamic glibc and now targets glibc 2.34 on both architectures.

### Compatibility and validation

- QzipChunk now bundles Qziplib 0.1.0 (C ABI 2). Existing QZ 1.1.1 archives
  and numbered chunks need no conversion. When building from source, use a
  fresh build directory. Both `encode` and `merge` report an error if the
  Qziplib headers and linked library disagree on the ABI version.
- `qchunk merge` now checks the reference ID alongside the reference name
  and MD5 digest in every chunk, including the terminal chunk. A mismatch
  stops the merge before the output archive is published.

## QzipChunk v0.1.1 (2026-12-25)

### Features

- `qchunk encode` accepts `-c bit2` or `--codec bit2` for two-bit sequence
  encoding. BWT remains the default and can be selected with `--codec bwt`.
- `--block` replaces `--block-size`. Update existing scripts to use `--block`
  or `-b`. The default FASTQ block size remains 128 MiB.
- `qchunk merge` detects BIT2 or BWT automatically and rejects transfers
  that mix codecs or use an unsupported codec.


## QzipChunk v0.1.0 (2026-12-17)

QzipChunk lets you start transferring a plain or gzip-compressed FASTQ file while compression
is still running. The receiver can assemble the final QZ archive as chunks arrive.

### Features

- `qchunk encode` reads plain or gzip-compressed FASTQ through the same `-i`
  option and compresses complete records in parallel. Each numbered
  DATA file is an independent QZ archive that can be sent as soon as it appears.
- `qchunk merge` waits for missing numbers, checks each archive and copies the
  compressed blocks in order into one QZ member without recompression.
- `manifest.json` records the original filename, record counts and SHA-256
  digest of each DATA file. Run `python3 tools/verify_manifest.py recv` to
  check a complete transfer against a trusted manifest.

### Quick start

Run the first command on the sender and the second on the receiver.

```sh
qchunk encode -i sample.fastq.gz -d send -t 8 -b 128
qchunk merge -d recv -o sample.qz
```

Use your transfer tool to copy the numbered `.qz` files, including the final
empty member, and `manifest.json` from `send` to `recv`. Make each file visible
under its final name only after the copy completes. Leave hidden `.part` files
on the sender.
