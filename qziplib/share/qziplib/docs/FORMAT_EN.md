# QZ streaming archive format 1.1.1

[Simplified Chinese](FORMAT_ZH.md)

Each member consists of one 1024-byte header, zero or more DATA records and
one END record. Integers are little endian. An empty member contains only its
header and END. A writer can produce the complete archive on a pipe.

## Member header

![Byte layout of the 1024-byte Qzip member header, with the offset and size of each field.](image/member_header_en.png)

| Offset | Bytes | Contents |
| ---: | ---: | --- |
| 0 | 8 | ASCII `!qzip` followed by three zero bytes |
| 8 | 4 | QZ archive format version, currently 1, 1, 1, 0, independent of the SDK release |
| 12 | 4 | Codec and BWT chunk size in MiB |
| 16 | 128 | NUL-terminated FASTQ basename |
| 144 | 128 | NUL-terminated reference basename |
| 272 | 64 | Four reference MD5 digests in FASTA, BWT, SA, PAC order |
| 336 | 4 | Reference registry identifier |
| 340 | 4 | Modification time |
| 344 | 680 | Extension space |

The member header stores `format_version` as major, minor, stage and a reserved byte
(written as zero). The writer uses `QZIP_FORMAT_MAJOR`, `QZIP_FORMAT_MINOR` and
`QZIP_FORMAT_STAGE`. The reader checks only major and minor for version compatibility
and returns `QZIP_EUNSUPPORTED` if either differs. Use `qzip_get_member_info()` to
read the current member's `version[4]` and `qzip_format_version()` to query the
format written by the linked library.

The registry identifier and modification time default to zero in each new
member. With `QZIP_ENCODE_TIMESTAMP`, a QZ writer stores the time each
member starts as unsigned Unix seconds at offset 340. `qzip_get_member_info` exposes
the registry ID as `refer_id`, the reference basename as `refer_name` and the
fourth digest (PAC) as `refer_md5`. A reader reports `QZIP_FIDELITY_UNKNOWN`. Input fidelity is an
encoder policy. Codec configuration and the reference digests must agree
across the members of an archive.

## DATA and END

Both record types start with the following 512-byte header.

![Shared 512-byte header for DATA and END. DATA stores the name, sequence and quality payloads in that order. END stores member totals and has a 0-byte payload.](image/data_end_layout_en.png)

| Offset | Bytes | DATA | END |
| ---: | ---: | --- | --- |
| 0 | 8 | Payload bytes | Member payload bytes |
| 8 | 8 | Reconstructed FASTQ bytes | Member FASTQ bytes |
| 16 | 8 | FASTQ records | Number of DATA records |
| 24, 32, 40 | 4 each | Compressed name, sequence and quality sizes | Zero |
| 28, 36, 44 | 4 each | Maximum reconstructed line lengths including LF | Zero |
| 48 | 48 | Three compressed-stream MD5 digests | Zero |
| 96 | 48 | Three reconstructed-column MD5 digests | Zero |
| 144 | 4 | Zero | END (1), with MORE_MEMBERS (2) when another member follows |
| 148 | 364 | Extension space | Extension space |

The name, sequence and quality payloads follow DATA in that order. Their
lengths sum to the 64-bit payload length. FASTQ byte counts include all line
terminators and each canonical plus line. END has zero payload. Its three
counters must match the observed DATA records. MORE_MEMBERS promises a
complete next member. The final END must be followed by physical EOF.

In a reference-coded sequence stream, the byte after the method and four
32-bit alignment counts specifies the number of coordinate bits above bit 31.
When the reference length fits in 32 bits, the encoder sets this width to
zero and omits the upper bits. The decoder clears the coordinate arrays
before reading the low 32 bits in this case.

## Independent blocks

`qzip_block_export` writes a complete archive with exactly one member, one
DATA and a final END. `qzip_block_parse` verifies that framing, the resource
limits and END totals. The destination block owns its bytes and can be filled again.
Block transfers preserve the stored checksums. Use `qzip_block_verify` or
`qzip_block_decompress` to verify the payload.
`qzip_block_get_stream` exposes a borrowed view of any compressed column.
`qzip_write_block` appends the DATA record to a matching member and updates
the destination member's totals.
