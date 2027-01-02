/*************************************************************************
    > File Name: qzip.h
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
    > Created Time: 2026-12-04 10:36:26
 ************************************************************************/


/*!
 * @file qzip.h
 * @brief Public C99 API for FASTQ streams, QZ archives and independent compressed blocks.
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for the public function groups and calling workflows.
 * @note Block and stream operations are synchronous. Whole-file helpers can use worker threads.
 *     Failures are returned to the caller. Mutable handles require caller synchronization.
 */

#ifndef QZIPLIB_QZIP_H_
#define QZIPLIB_QZIP_H_

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>


/*!
 * @brief Mark public C functions for shared-library export or import.
 * @note QZIPLIB_BUILDING selects Windows DLL exports; consumers import unless QZIPLIB_STATIC is set. GCC/Clang give
 * these symbols default visibility while private SDK symbols remain hidden. This macro does not change C linkage or
 * function signatures.
 */
#if defined(_WIN32) && !defined(QZIPLIB_STATIC)
#if defined(QZIPLIB_BUILDING)
#define QZIP_API __declspec(dllexport)
#else
#define QZIP_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define QZIP_API __attribute__((visibility("default")))
#else
#define QZIP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif


/*!
 * @defgroup qzip_api_setup Configuration, versions and diagnostics
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for usage and ownership.
 * @{
 */

/* Release version */
#define QZIPLIB_VERSION_MAJOR 0
#define QZIPLIB_VERSION_MINOR 1
#define QZIPLIB_VERSION_STAGE 2
#define QZIPLIB_STRINGIFY_IMPL(value) #value
#define QZIPLIB_STRINGIFY(value) QZIPLIB_STRINGIFY_IMPL(value)
#define QZIPLIB_VERSION_STRING                                  \
    QZIPLIB_STRINGIFY(QZIPLIB_VERSION_MAJOR)                    \
    "." QZIPLIB_STRINGIFY(QZIPLIB_VERSION_MINOR)                \
    "." QZIPLIB_STRINGIFY(QZIPLIB_VERSION_STAGE)


/* QZ archive format written by this SDK, independent of the SDK release. */
#define QZIP_FORMAT_MAJOR 1
#define QZIP_FORMAT_MINOR 1
#define QZIP_FORMAT_STAGE 1
#define QZIP_FORMAT_STRING                                      \
    QZIPLIB_STRINGIFY(QZIP_FORMAT_MAJOR)                        \
    "." QZIPLIB_STRINGIFY(QZIP_FORMAT_MINOR)                    \
    "." QZIPLIB_STRINGIFY(QZIP_FORMAT_STAGE)


/** @brief C ABI compatibility number, independent of the release version. */
#define QZIPLIB_ABI_VERSION 3u

/*!
 * @brief Get the SDK release version of the linked library.
 * @return A borrowed, NUL-terminated version string with library lifetime.
 */
QZIP_API const char *qzip_version(void);


/*!
 * @brief Get the C ABI version of the linked library.
 * @return The ABI version, corresponding to QZIPLIB_ABI_VERSION for a matching header/library.
 */
QZIP_API uint32_t qzip_abi_version(void);


/*!
 * @brief Get the QZ archive format version written by the linked library.
 * @return A borrowed, NUL-terminated version string with library lifetime.
 * @see qzip_get_member_info for the version stored in a specific member.
 */
QZIP_API const char *qzip_format_version(void);


/* Sized descriptor contract (ABI 3).
 * Pass sizeof the caller's allocation. It must hold the full public type and fit in uint32_t.
 * Valid initializers preserve the declared size and leave any extra trailing bytes untouched.
 * Invalid sizes clear struct_size when the supplied storage holds at least that field.
 * NULL and storage smaller than the size field are left untouched.
 */

/*!
 * @brief Fixed-width operation status returned by the SDK.
 * @note Compare the return value with these constants. Negative values indicate errors. Use qzip_status_string for
 *     a generic description or pass an initialized qzip_error_t to receive call-specific diagnostics.
 */
typedef int32_t qzip_status_t;
#define QZIP_OK 0               /**< The operation succeeded. */
#define QZIP_EOF 1              /**< A read reached the end of the input, member or archive, depending on the API. */
#define QZIP_EINVAL (-1)        /**< An argument, option value or descriptor is invalid. */
#define QZIP_ENOMEM (-2)        /**< A memory allocation failed. */
#define QZIP_EIO (-3)           /**< A file or I/O callback operation failed. */
#define QZIP_ETRUNCATED (-4)    /**< Input ended before a required record or field was complete. */
#define QZIP_ECORRUPT (-5)      /**< Encoded data is malformed or internally inconsistent. */
#define QZIP_ECHECKSUM (-6)     /**< A compressed-stream or decoded-content checksum did not match. */
#define QZIP_EUNSUPPORTED (-7)  /**< The format, version or input content is unsupported. */
#define QZIP_ELIMIT (-8)        /**< A resource limit or destination buffer capacity was exceeded. */
#define QZIP_EREFERENCE (-9)    /**< The required reference index is missing, incomplete or mismatched. */
#define QZIP_ESTATE (-10)       /**< The operation is invalid for the current state of the handle or cache. */
#define QZIP_EINTERNAL (-11)    /**< An internal library operation failed. */


/*!
 * @brief Caller-owned diagnostic details for a failed SDK operation.
 * @note Initialize before use. Success need not clear an older error. Index fields are zero-based when supplied by a
 *     file operation; zero is also the default for non-file errors.
 */
typedef struct qzip_error {
    uint32_t struct_size;  /**< Initialized structure size in bytes. */
    qzip_status_t code;    /**< QZIP_E* failure status. */
    int32_t system_errno;  /**< errno captured for QZIP_EIO; zero for other status codes. */
    uint32_t reserved;     /**< Reserved for future extension; initialized to zero. */
    uint64_t member_index; /**< Failing member index when available. */
    uint64_t block_index;  /**< Failing block index when available. */
    uint64_t record_index; /**< Failing record/cursor index when available. */
    char message[256];     /**< NUL-terminated diagnostic text. */
} qzip_error_t;

/*!
 * @brief Initialize a caller-owned diagnostic structure.
 *
 * @param[out] error Destination diagnostic structure; NULL is permitted.
 * @param[in] struct_size Allocated destination size; pass sizeof(*error).
 * @note The ABI 3 sized descriptor contract applies.
 */
QZIP_API void qzip_error_init(qzip_error_t *error, size_t struct_size);

/*!
 * @brief Describe a status code in English.
 *
 * @param[in] status A QZIP_OK, QZIP_EOF or QZIP_E* status value.
 * @return A borrowed, NUL-terminated string with library lifetime; unknown codes describe an internal error.
 */
QZIP_API const char *qzip_status_string(qzip_status_t status);

/* Opaque handles */

/*!
 * @brief Owned synchronous QZ stream; release with qzip_close or qzip_abort.
 */
typedef struct qzip_file qzip_file_t;

/*!
 * @brief Owned raw FASTQ stream for cache input/output; release with qzip_fastq_close or qzip_fastq_abort.
 */
typedef struct qzip_fastq qzip_fastq_t;

/*!
 * @brief Owned reusable codec workspace; release with qzip_ctx_destroy.
 */
typedef struct qzip_ctx qzip_ctx_t;

/*!
 * @brief Owned reusable batch of FASTQ records. Create with qzip_cache_create and release with qzip_cache_destroy.
 */
typedef struct qzip_cache qzip_cache_t;

/*!
 * @brief Owned compressed block with reusable payload storage. Release with qzip_block_destroy.
 */
typedef struct qzip_block qzip_block_t;

/*!
 * @brief Immutable shared reference index; retain/release with qzip_refer_*.
 */
typedef struct qzip_refer qzip_refer_t;

/*!
 * @brief Immutable shared quality model; retain/release with qzip_model_*.
 */
typedef struct qzip_model qzip_model_t;

/* FASTQ caches and borrowed record views */

/* Pass one stream index to qzip_block_get_stream. */
#define QZIP_STREAM_NAME     0u  /**< FASTQ read names. */
#define QZIP_STREAM_SEQUENCE 1u  /**< FASTQ nucleotide sequences. */
#define QZIP_STREAM_QUALITY  2u  /**< FASTQ quality strings. */


/*!
 * @brief Borrowed byte string with an explicit length.
 * @note Fields need not be NUL-terminated. The owner of data controls the view lifetime.
 */
typedef struct qzip_string {
    const char *data; /**< Borrowed byte pointer; this structure does not free it. */
    size_t size;      /**< Number of bytes, excluding any terminating NUL. */
} qzip_string_t;

/*!
 * @brief Borrowed fields of one four-line FASTQ record.
 * @note Fields exclude LF. Strict fidelity requires nonempty uppercase A/C/G/T/N sequence, equal sequence/quality
 *     lengths, ASCII quality values 33..126, and a plus field of exactly "+". NORMALIZE uppercases canonical
 *     bases, maps IUPAC ambiguity codes to N and drops plus comments before computing content checksums.
 *     Names require @ followed by at least one byte. CR/LF/NUL within fields are
 *     rejected.
 */
typedef struct qzip_record {
    qzip_string_t name;     /**< Read name including its leading @. */
    qzip_string_t sequence; /**< Nucleotide sequence without a line ending. */
    qzip_string_t plus;     /**< Plus line including its leading +. */
    qzip_string_t quality;  /**< ASCII quality characters, one per nucleotide. */
} qzip_record_t;

/* After qzip_option_init, assign one QZIP_CODEC_* value to qzip_option_t.codec. Decoders use the stored codec. */
#define QZIP_CODEC_BIT2 1u               /**< Reference-free two-bit packing of A/C/G/T. N positions are carried in
                                          * the quality stream. */
#define QZIP_CODEC_BWT 2u                /**< Reference-free BWT/BCM encoding (default). Set bwt_chunk_mb to 16, 32
                                          * or 64 to select a sub-block size. */
#define QZIP_CODEC_REFERENCE 3u          /**< Reference-based encoding. Set qzip_option_t.reference to an index
                                          * loaded with QZIP_REFER_ENCODE. */


/* Set qzip_option_t.fidelity to STRICT or NORMALIZE independently of the codec. */
#define QZIP_FIDELITY_STRICT 0u          /**< Preserve supported FASTQ input (default). Requires uppercase A/C/G/T/N,
                                          * a bare '+' line and LF endings. */
#define QZIP_FIDELITY_NORMALIZE 1u       /**< Normalize before encoding. Uppercase A/C/G/T, map ambiguity codes to N
                                          * and discard '+' line comments. When reading FASTQ text, convert CRLF to
                                          * LF. Decoding returns the normalized content. */
#define QZIP_FIDELITY_UNKNOWN UINT32_MAX /**< Reported in qzip_member_info_t.fidelity when the member header has no
                                          * fidelity declaration. */


/* Pass a nonzero bitwise OR of QZIP_VERIFY_* values as flags to qzip_block_verify, qzip_verify_file or
 * qzip_verify_stream. On success, checked_flags includes the requested bits and QZIP_VERIFY_STRUCTURE.
 */
#define QZIP_VERIFY_STRUCTURE 1u         /**< Check layout, headers and lengths. File and stream checks also validate
                                          * member END records. */
#define QZIP_VERIFY_COMPRESSED 2u        /**< Check structure and the MD5 of each compressed stream. */
#define QZIP_VERIFY_DECODED 4u           /**< Check structure and compressed MD5s, then decode and check the MD5 of
                                          * each reconstructed column. */

/* Compression options and limits */

/** @brief Collect optional encoding diagnostics for qzip_block_get_info. */
#define QZIP_ENCODE_STATS 1u
/** @brief Set the current Unix time when a QZ writer starts each member. */
#define QZIP_ENCODE_TIMESTAMP 2u

/*!
 * @brief Encoder configuration, decoder resources and resource limits.
 * @note Initialize with qzip_option_init before setting individual fields. Options borrow the reference and
 *     model. Codec contexts and QZ streams retain them. FASTQ streams and caches copy the policy and limits
 *     without retaining resources.
 * @note Opening a QZ writer or encoding a block checks the encoder settings. Decoding uses the codec and
 *     BWT chunk size from the compressed metadata.
 * @note thread_count sets the worker count for qzip_compress_file, qzip_decompress_file and qzip_verify_file.
 *     Zero selects one worker. Each call also starts a reader thread and, except for verification, a writer
 *     thread. Each call joins all started threads before returning. Block and stream operations run on
 *     the calling thread.
 * @note memory_limit_bytes applies to each codec or reference workspace. Decoding counts both the codec arena
 *     and the full retained capacity of the destination cache. Other input buffers, serialized blocks, I/O
 *     buffers and private third-party allocations are outside this budget.
 */
typedef struct qzip_option {
    uint32_t struct_size;  /**< Initialized structure size in bytes. */
    uint32_t codec;        /**< QZIP_CODEC_* encoder selection; default BWT; decode uses block metadata. */
    uint32_t fidelity;     /**< QZIP_FIDELITY_* policy; default STRICT. */
    uint32_t bwt_chunk_mb; /**< Encoder BWT sub-block: 16/32/64 MiB; default 32; separate from FASTQ batch size. */
    uint64_t target_block_bytes; /**< Automatic FASTQ batch target; default 64 MiB; complete records may exceed it. */
    uint64_t max_block_bytes;    /**< Record-batch/encoded-payload byte limit; default 256 MiB. */
    uint64_t max_record_bytes;   /**< Maximum complete FASTQ record bytes; default 8 MiB. */
    uint64_t memory_limit_bytes; /**< Codec workspace budget; default 512 MiB; zero disables it. */
    qzip_refer_t *reference;     /**< Borrowed reference index, or NULL if unused. */
    qzip_model_t *model;         /**< Borrowed quality model, or NULL for the embedded model. */
    uint64_t thread_count;       /**< Whole-file codec workers: 1..256; default 1; zero also selects 1. */
    uint64_t encode_flags;       /**< QZIP_ENCODE_STATS and/or QZIP_ENCODE_TIMESTAMP. Default zero. */
    uint64_t reserved[6];        /**< Reserved extension storage; keep zero. */
} qzip_option_t;

/*!
 * @brief Initialize compression options and resource limits to their defaults.
 *
 * @param[out] options Caller-owned options structure.
 * @param[in] struct_size Allocated destination size; pass sizeof(*options).
 * @return QZIP_OK on success, or QZIP_EINVAL for a NULL destination or invalid size.
 * @note Defaults: BWT, strict fidelity, 32 MiB BWT chunks, 64 MiB target blocks, 256 MiB maximum blocks,
 *     8 MiB maximum records and a 512 MiB workspace budget per codec context. Whole-file thread_count defaults to 1.
 */
QZIP_API qzip_status_t qzip_option_init(qzip_option_t *options, size_t struct_size);

/* Synchronous I/O callbacks */

/*!
 * @brief Blocking callbacks for a synchronous QZ transport.
 * @note Initialize with qzip_io_init. Callbacks return QZIP_OK or a negative status and must not throw C++ exceptions.
 *     Positive short transfers are supported. Successful open copies this descriptor; user_data remains caller-managed
 *     unless close responsibility is transferred with QZIP_IO_OWN.
 */
typedef struct qzip_io {
    uint32_t struct_size; /**< Initialized descriptor size in bytes. */
    uint32_t flags;       /**< Zero or QZIP_IO_OWN; OWN requires a close callback. */
    void *user_data;      /**< Caller transport state passed unchanged to callbacks. */
    /*!
     * @brief Read at most capacity bytes from the transport.
     *
     * @param[in] user_data Caller transport state.
     * @param[out] buffer Destination byte storage.
     * @param[in] capacity Maximum bytes requested.
     * @param[out] bytes_read Transferred count, between zero and capacity.
     * @return QZIP_OK for a transfer; QZIP_OK with zero bytes means EOF; negative status on failure.
     */
    qzip_status_t (*read)(void *user_data, void *buffer, size_t capacity, size_t *bytes_read);
    /*!
     * @brief Write at most size bytes to the transport.
     *
     * @param[in] user_data Caller transport state.
     * @param[in] data Source bytes.
     * @param[in] size Maximum bytes requested.
     * @param[out] bytes_written Transferred count, between zero and size.
     * @return QZIP_OK for progress; a successful zero-byte write is treated as an I/O error.
     */
    qzip_status_t (*write)(void *user_data, const void *data, size_t size, size_t *bytes_written);
    /*!
     * @brief Seek the transport and report its absolute position.
     * @note Optional. Sequential FASTQ and QZ operations, including member finalization, work without seek.
     *
     * @param[in] user_data Caller transport state.
     * @param[in] offset Signed byte offset.
     * @param[in] whence SEEK_SET, SEEK_CUR or SEEK_END.
     * @param[out] position Resulting absolute byte offset.
     * @return QZIP_OK on success; a negative QZIP_E* status on failure.
     */
    qzip_status_t (*seek)(void *user_data, int64_t offset, int whence, uint64_t *position);
    /*!
     * @brief Flush transport output buffers.
     *
     * @param[in] user_data Caller transport state.
     * @return QZIP_OK on success; a negative QZIP_E* status on failure.
     * @note Optional callback.
     */
    qzip_status_t (*flush)(void *user_data);
    /*!
     * @brief Close transport resources after ownership is transferred.
     *
     * @param[in] user_data Caller transport state.
     * @return QZIP_OK on success; a negative QZIP_E* status on failure.
     * @note Optional unless OWN is set. Called exactly once after successful owned open, including abort; never called
     *     by failed open.
     */
    qzip_status_t (*close)(void *user_data);
} qzip_io_t;

#define QZIP_IO_OWN 1u
/*!
 * @brief Initialize an empty synchronous I/O callback descriptor.
 *
 * @param[out] io Caller-owned descriptor; NULL is permitted.
 * @param[in] struct_size Allocated destination size; pass sizeof(*io).
 * @note Fill the callbacks and user_data after successful initialization.
 */
QZIP_API void qzip_io_init(qzip_io_t *io, size_t struct_size);

/** @} */

/*!
 * @defgroup qzip_api_cache Writable FASTQ record caches
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for usage and ownership.
 * @{
 */

/*!
 * @brief Create an empty reusable batch of owned FASTQ records.
 *
 * @param[in] options Validation/fidelity options and limits, or NULL for defaults.
 * @param[out] out Required destination; set to NULL on failure and a caller-owned cache on success.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Release the cache with qzip_cache_destroy. The cache copies options but does not retain model/reference
 *     resources.
 */
QZIP_API qzip_status_t qzip_cache_create(const qzip_option_t *options, qzip_cache_t **out, qzip_error_t *error);

/*!
 * @brief Reserve capacity for FASTQ record slots without changing the record count.
 *
 * @param[in,out] cache Cache to grow.
 * @param[in] records Minimum record-slot capacity.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Slot capacity is bounded by the number of minimum-size FASTQ records that fit in max_block_bytes.
 *     Storage grows only when needed. Treat borrowed cache views as invalid after reserve.
 */
QZIP_API qzip_status_t qzip_cache_reserve(qzip_cache_t *cache, uint64_t records, qzip_error_t *error);

/*!
 * @brief Validate, copy and append a complete FASTQ record.
 *
 * @param[in,out] cache Destination record batch.
 * @param[in] record Borrowed input fields; the cache makes its own copy.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note max_record_bytes bounds the input including four LFs and any plus comment. max_block_bytes bounds the
 *     stored FASTQ including each canonical "+\n" line. A rejected append preserves prior records.
 *     Reacquire borrowed views after append.
 */
QZIP_API qzip_status_t qzip_cache_append(qzip_cache_t *cache, const qzip_record_t *record, qzip_error_t *error);

/*!
 * @brief Borrow a record view from a cache.
 *
 * @param[in] cache Source record batch.
 * @param[in] index Zero-based record index, less than qzip_cache_count(cache).
 * @param[out] record Required destination for non-owning field views.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note All fields exclude LF. The plus field reads "+". The view expires when the cache is modified,
 *     compressed in place or destroyed.
 */
QZIP_API qzip_status_t qzip_cache_get(const qzip_cache_t *cache, uint64_t index, qzip_record_t *record, qzip_error_t *error);

/*!
 * @brief Get the number of records currently stored in a cache.
 *
 * @param[in] cache Source batch, or NULL.
 * @return The record count, or zero for NULL.
 */
QZIP_API uint64_t qzip_cache_count(const qzip_cache_t *cache);

/*!
 * @brief Get the decoded FASTQ byte size of a record batch.
 *
 * @param[in] cache Source batch, or NULL.
 * @return Canonical FASTQ bytes, including the four line endings, or zero for NULL.
 */
QZIP_API uint64_t qzip_cache_bytes(const qzip_cache_t *cache);

/*!
 * @brief Serialize one nonempty FASTQ cache as one independent level-6 gzip member.
 * @param[in] cache Borrowed, unconsumed batch. Its records are unchanged.
 * @param[out] buffer Caller-owned storage, disjoint from the cache, or NULL to query a bound.
 * @param[in] capacity Writable bytes. Supply at least the queried bound.
 * @param[out] size Upper bound on query or QZIP_ELIMIT, actual member size on success.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK on query/success, QZIP_ELIMIT for short storage, or another negative status.
 * @note The call uses a temporary plain buffer of qzip_cache_bytes(cache) bytes and a
 *     private compressor. No pointer is retained. Concatenate results in record order.
 */
QZIP_API qzip_status_t qzip_cache_gzip(
    const qzip_cache_t *cache, void *buffer, size_t capacity, size_t *size, qzip_error_t *error);

/*!
 * @brief Empty a record cache while retaining allocated storage for reuse.
 *
 * @param[in,out] cache Cache to clear; NULL is permitted.
 * @note Invalidates borrowed views and resets record/byte counts.
 */
QZIP_API void qzip_cache_clear(qzip_cache_t *cache);

/*!
 * @brief Release a cache and all of its record storage.
 *
 * @param[in] cache Caller-owned cache; NULL is permitted.
 * @note Consumes the handle and invalidates every borrowed view.
 */
QZIP_API void qzip_cache_destroy(qzip_cache_t *cache);

/** @} */

/*!
 * @defgroup qzip_api_fastq FASTQ stream input and output
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for usage and ownership.
 * @{
 */

/*!
 * @brief Open a raw FASTQ path for synchronous cache input or output.
 * @param[in] path FASTQ path; .gz/.bz2 suffixes select compressed wrapping.
 * @param[in] mode "rb" to read or "wb" to create/truncate output.
 * @param[in] options Fidelity, target batch size and limits; NULL selects defaults.
 * @param[out] out Owned FASTQ handle on success; NULL on failure.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK on success; a negative status on failure.
 * @note Codec, model and reference settings are unused. Use qzip_qzip_open for a QZ archive.
 */
QZIP_API qzip_status_t qzip_fastq_open(
    const char *path, const char *mode, const qzip_option_t *options, qzip_fastq_t **out, qzip_error_t *error);

/*!
 * @brief Open a FASTQ transport using caller-supplied blocking callbacks.
 * @param[in] io Initialized descriptor; requires read for rb or write for wb.
 * @param[in] mode "rb" or "wb"; seeking is not required.
 * @param[in] options Fidelity, target batch size and limits; NULL selects defaults.
 * @param[out] out Owned FASTQ handle on success; NULL on failure.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK on success; a negative status on failure.
 * @note Successful open copies callbacks and transfers close responsibility only with QZIP_IO_OWN.
 * Failed open leaves transport ownership with the caller. Callbacks must not throw C++ exceptions.
 */
QZIP_API qzip_status_t qzip_fastq_open_io(
    const qzip_io_t *io, const char *mode, const qzip_option_t *options, qzip_fastq_t **out, qzip_error_t *error);

/*!
 * @brief Read complete FASTQ records into a reusable cache.
 * @param[in,out] file Read-mode raw FASTQ stream.
 * @param[in,out] cache Destination cleared before reading; its own limits also apply.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK with a nonempty batch, QZIP_EOF with an empty batch, or a negative status.
 * @note Uses target_block_bytes and keeps complete records, so a batch may exceed the target but never the
 * destination byte limit. A record that would exceed that limit is deferred to the next batch. Normalization
 * follows the stream policy; malformed/truncated input returns an error and may leave a partial batch.
 */
QZIP_API qzip_status_t qzip_fastq_read_cache(qzip_fastq_t *file, qzip_cache_t *cache, qzip_error_t *error);

/*!
 * @brief Write a cache as canonical four-line FASTQ without changing its records.
 * @param[in,out] file Write-mode raw FASTQ stream.
 * @param[in] cache Source batch; an empty batch is permitted.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK on success; a negative status on failure.
 */
QZIP_API qzip_status_t qzip_fastq_write_cache(qzip_fastq_t *file, const qzip_cache_t *cache, qzip_error_t *error);

/*!
 * @brief Flush FASTQ output, close owned transport and release the handle.
 * @param[in] file Owned FASTQ handle; consumed even on failure.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK on success; a negative status on failure.
 * @note Closing a reader does not check unread records. Owned close is called exactly once.
 */
QZIP_API qzip_status_t qzip_fastq_close(qzip_fastq_t *file, qzip_error_t *error);

/*!
 * @brief Release a FASTQ handle and close owned transport without reporting final errors.
 * @param[in] file Owned FASTQ handle; NULL is permitted.
 */
QZIP_API void qzip_fastq_abort(qzip_fastq_t *file);

/** @} */

/*!
 * @defgroup qzip_api_blocks Independent blocks and integrity checks
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for usage and ownership.
 * @{
 */

/*!
 * @brief Encoding method and payload size for one read-name field.
 */
typedef struct qzip_name_field {
    uint32_t method;        /**< QZ name field encoding method ID. */
    uint32_t encoded_bytes; /**< Field payload length, excluding the name stream directory. */
} qzip_name_field_t;

/*!
 * @brief Optional per-block diagnostics. Stream arrays are indexed by QZIP_STREAM_*.
 * @note The block owns name_fields until it is cleared, replaced or destroyed. Reusing the
 *     cache or context does not invalidate the array.
 */
typedef struct qzip_encode_stats {
    uint32_t original_bytes[3];           /**< Encoder input bytes per stream, including line breaks. */
    uint32_t encoded_bytes[3];            /**< Compressed bytes per stream. */
    uint32_t quality_method;              /**< 1 constant, 2 RLE/Huffman, 3 PPM, 4 range coding. */
    uint32_t ppm_order;                   /**< Selected order for PPM, zero otherwise. */
    float map_ratio;                      /**< Aligned fraction for reference coding, -1 otherwise. */
    uint32_t name_field_count;            /**< Number of entries in name_fields. */
    const qzip_name_field_t *name_fields; /**< Read-only, in encoding order. */
} qzip_encode_stats_t;

/*!
 * @brief Metadata for an independent compressed block.
 * @note Initialize with qzip_block_info_init using the full structure size, even when stats are disabled.
 */
typedef struct qzip_block_info {
    uint32_t struct_size;      /**< Initialized structure size in bytes. */
    uint32_t codec;            /**< QZIP_CODEC_* used to encode this block. */
    uint32_t bwt_chunk_mb;     /**< BWT chunk size recorded for decoding. */
    uint32_t reserved;         /**< Reserved extension field; initialized to zero. */
    uint64_t record_count;     /**< Number of FASTQ records in the block. */
    uint64_t decoded_bytes;    /**< FASTQ byte count including LF; zero when legacy data lacks an exact count. */
    uint64_t encoded_bytes;    /**< Legacy 512-byte block header plus three compressed payloads. */
    uint8_t refer_md5[16];     /**< MD5 of the packed reference (.pac) for the reference codec, otherwise zero. */
    qzip_encode_stats_t stats; /**< Zero if disabled or loaded from disk. Only name_fields is borrowed. */
} qzip_block_info_t;

/*!
 * @brief Integrity-check counters and completed check flags.
 * @note Initialize before verification. Block verification accumulates counters; file verification replaces them with
 *     operation-local results. Errors can leave partial progress.
 */
typedef struct qzip_verify_report {
    uint32_t struct_size;     /**< Initialized structure size in bytes. */
    uint32_t checked_flags;   /**< Requested/completed QZIP_VERIFY_* flags; includes structure checks. */
    uint64_t members_checked; /**< Members visited during file verification. */
    uint64_t blocks_checked;  /**< Successfully checked blocks. */
    uint64_t records_checked; /**< Records declared in successfully checked blocks. */
    uint64_t bytes_checked;   /**< Checked encoded block bytes, including legacy block headers. */
} qzip_verify_report_t;

/*!
 * @brief Initialize a caller-owned block metadata structure.
 *
 * @param[out] info Destination structure; NULL is permitted.
 * @param[in] struct_size Allocated destination size; pass sizeof(*info).
 * @note The ABI 3 sized descriptor contract applies.
 */
QZIP_API void qzip_block_info_init(qzip_block_info_t *info, size_t struct_size);

/*!
 * @brief Initialize a caller-owned verification report structure.
 *
 * @param[out] report Destination structure; NULL is permitted.
 * @param[in] struct_size Allocated destination size; pass sizeof(*report).
 * @note The ABI 3 sized descriptor contract applies.
 */
QZIP_API void qzip_verify_report_init(qzip_verify_report_t *report, size_t struct_size);

/*!
 * @brief Create an empty reusable block whose payload storage grows on demand.
 * @param[out] out Receives an owned block on success and NULL on failure.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK on success or a negative status on failure.
 * @note Destroy the block with qzip_block_destroy after its final use.
 */
QZIP_API qzip_status_t qzip_block_create(qzip_block_t **out, qzip_error_t *error);

/*!
 * @brief Reserve storage while preserving the current encoded content.
 * @param[in,out] block Created reusable block.
 * @param[in] capacity Minimum capacity in bytes, including the DATA header and payload.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK on success or a negative status on failure.
 * @note Growth invalidates borrowed views. Compression, parsing and reading also grow the buffer as needed.
 */
QZIP_API qzip_status_t qzip_block_reserve(qzip_block_t *block, size_t capacity, qzip_error_t *error);

/*!
 * @brief Discard the current content and invalidate borrowed views while retaining allocated storage.
 * @param[in,out] block Reusable block, or NULL.
 * @note Operations that require encoded data return QZIP_ESTATE for an empty block.
 */
QZIP_API void qzip_block_clear(qzip_block_t *block);

/*!
 * @brief Copy metadata from an independent compressed block.
 *
 * @param[in] block Source compressed block.
 * @param[out] info Destination initialized by qzip_block_info_init.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 */
QZIP_API qzip_status_t qzip_block_get_info(const qzip_block_t *block, qzip_block_info_t *info, qzip_error_t *error);

/*!
 * @brief Borrow the compressed bytes of one stream in a DATA block.
 * @param[in] block Source block.
 * @param[in] stream One of QZIP_STREAM_NAME, QZIP_STREAM_SEQUENCE or QZIP_STREAM_QUALITY.
 * @param[out] data Read-only payload pointer, valid until the block is modified or destroyed.
 * @param[out] size Payload size in bytes, excluding the block header.
 * @param[out] error Optional diagnostic details on failure.
 * @return QZIP_OK on success or a negative status on failure.
 */
QZIP_API qzip_status_t qzip_block_get_stream(
    const qzip_block_t *block, uint32_t stream, const uint8_t **data, size_t *size, qzip_error_t *error);

/*!
 * @brief Export one compressed block as a complete, single-member .qz archive.
 * @note The member header carries the block's codec configuration and reference identity.
 *     One DATA record and the final END record follow the header.
 *
 * @param[in] block Source compressed block; remains unchanged.
 * @param[out] buffer Caller-owned output storage, or NULL to query the required size.
 * @param[in] capacity Available buffer bytes; ignored when buffer is NULL.
 * @param[out] size Required destination for the archive size, also set when capacity is insufficient.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success/query; QZIP_ELIMIT for insufficient capacity; another negative status on failure.
 * @note The caller owns the exported bytes. No allocation is performed by this function.
 */
QZIP_API qzip_status_t qzip_block_export(
    const qzip_block_t *block, void *buffer, size_t capacity, size_t *size, qzip_error_t *error);

/*!
 * @brief Fill an existing block from a complete, single-member .qz archive containing exactly one DATA record.
 *
 * @param[in] data Borrowed archive bytes.
 * @param[in] size Exact archive size from the member header through the final END record.
 * @param[in] limits Parser/resource limits, or NULL for defaults.
 * @param[in,out] out Created reusable block. Failure preserves its previous contents.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Validates the member header, limits and stream lengths before allocating the block payload.
 *     Requires a final END at the input boundary. Payload checksums are deferred to qzip_block_verify
 *     or qzip_block_decompress. Use QZIP_VERIFY_COMPRESSED before forwarding untrusted blocks.
 *     The caller can free the input bytes after parsing.
 */
QZIP_API qzip_status_t qzip_block_parse(
    const void *data, size_t size, const qzip_option_t *limits, qzip_block_t *out, qzip_error_t *error);

/*!
 * @brief Check block structure and the requested compressed or decoded checksums.
 *
 * @param[in,out] ctx Codec context; required for QZIP_VERIFY_DECODED, otherwise may be NULL.
 * @param[in] block Source block; remains unchanged.
 * @param[in,out] cache Required destination for QZIP_VERIFY_DECODED, otherwise untouched and may be NULL.
 * @param[in] flags Nonzero combination of QZIP_VERIFY_STRUCTURE, QZIP_VERIFY_COMPRESSED and QZIP_VERIFY_DECODED.
 * @param[in,out] report Initialized report to accumulate successful block checks, or NULL.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Every request checks structure. QZIP_VERIFY_COMPRESSED also verifies the MD5 of each compressed stream.
 *     QZIP_VERIFY_DECODED includes both checks and verifies decoded content. Reference blocks need a matching
 *     index for decoding.
 * @note QZIP_VERIFY_DECODED invalidates borrowed views of @p cache on entry. Success leaves readable records.
 *     Failure clears the records while retaining capacity. Only successful blocks update @p report.
 */
QZIP_API qzip_status_t qzip_block_verify(
    qzip_ctx_t *ctx, const qzip_block_t *block, qzip_cache_t *cache, uint32_t flags,
    qzip_verify_report_t *report, qzip_error_t *error);

/*!
 * @brief Release an independent compressed block and its bytes.
 *
 * @param[in] block Caller-owned block; NULL is permitted.
 * @note Consumes the handle.
 */
QZIP_API void qzip_block_destroy(qzip_block_t *block);

/** @} */

/*!
 * @defgroup qzip_api_codec Codec contexts and in-place compression
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for usage and ownership.
 * @{
 */

/*!
 * @brief Create a reusable synchronous compression/decompression context.
 *
 * @param[in] options Compression configuration and limits, or NULL for defaults.
 * @param[out] out Required destination; NULL on failure and a caller-owned context on success.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Copies options and retains supplied model/reference resources. Destroy with qzip_ctx_destroy. Mutable contexts
 *     require caller synchronization.
 */
QZIP_API qzip_status_t qzip_ctx_create(const qzip_option_t *options, qzip_ctx_t **out, qzip_error_t *error);

/*!
 * @brief Release codec workspace while keeping the context configuration and resources.
 *
 * @param[in,out] ctx Context to reset.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note The context remains usable; independent blocks already returned remain valid.
 */
QZIP_API qzip_status_t qzip_ctx_reset(qzip_ctx_t *ctx, qzip_error_t *error);

/*!
 * @brief Release a context, its workspace and retained resources.
 *
 * @param[in] ctx Caller-owned context; NULL is permitted.
 * @note Consumes the context; independent block handles remain valid.
 */
QZIP_API void qzip_ctx_destroy(qzip_ctx_t *ctx);

/*!
 * @brief Compress one nonempty FASTQ cache into an existing block, growing its buffer only as needed.
 * @param[in,out] ctx Reusable encoder context. Reference encoding requires a full encode reference.
 * @param[in,out] cache Writable FASTQ cache. Clear and refill it after encoding starts, including on failure.
 * @param[in,out] out Block created by qzip_block_create. Success replaces its contents and invalidates views.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK on success or a negative status on failure. Failure preserves the previous output block.
 * @note With QZIP_ENCODE_STATS set on the context, use qzip_block_get_info to access stats.
 *     The block owns its bytes independently of the context and cache. Finish all readers before reuse.
 */
QZIP_API qzip_status_t qzip_block_compress(
    qzip_ctx_t *ctx, qzip_cache_t *cache, qzip_block_t *out, qzip_error_t *error);

/*!
 * @brief Decode a compressed block directly into an existing cache and verify its contents.
 *
 * @param[in,out] ctx Reusable context; matching reference required for reference blocks.
 * @param[in] input Compressed block; remains unchanged.
 * @param[in,out] output Destination cache. The stricter context and cache record and block limits apply.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Borrowed output views expire on entry. Failure empties the cache and retains capacity. Success sets
 *     every line length and byte count so the cache can be compressed again. Decode uses the input metadata.
 */
QZIP_API qzip_status_t qzip_block_decompress(
    qzip_ctx_t *ctx, const qzip_block_t *input, qzip_cache_t *output, qzip_error_t *error);

/** @} */

/*!
 * @defgroup qzip_api_resources Quality models and reference indexes
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for usage and ownership.
 * @{
 */

/* Quality models */

/*!
 * @brief Load an immutable quality model with one owned reference.
 *
 * @param[in] path Model text path, or NULL for the embedded universal model.
 * @param[out] out Required destination; NULL on failure and an owned model reference on success.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Release with qzip_model_release. The embedded model is generated from resource/universal.txt at build
 * time and requires no file or working-directory lookup at runtime. A supplied path is used as-is without fallback.
 */
QZIP_API qzip_status_t qzip_model_load(const char *path, qzip_model_t **out, qzip_error_t *error);

/*!
 * @brief Retain one additional reference to an immutable model.
 *
 * @param[in] model Live model handle; NULL is permitted.
 * @note Reference-count updates are atomic. The caller must keep an existing reference alive during the call.
 */
QZIP_API void qzip_model_retain(qzip_model_t *model);

/*!
 * @brief Release one owned reference to an immutable model.
 *
 * @param[in] model Owned model reference; NULL is permitted.
 * @note The final release destroys the resource. Reference-count updates are atomic.
 */
QZIP_API void qzip_model_release(qzip_model_t *model);

/* Pass one QZIP_REFER_* value as usage to qzip_refer_load. Assign the returned handle to qzip_option_t.reference. */
#define QZIP_REFER_DECODE 0u             /**< Load .pac for decompression or decoded verification of reference-coded
                                          * blocks. */
#define QZIP_REFER_ENCODE 1u             /**< Load .pac, .bwt and .sa for reference-based compression. This handle
                                          * also supports decoding. */

/* Reference indexes */

/*!
 * @brief Load a BWA-derived reference index with one owned reference.
 *
 * @param[in] prefix Index path prefix, excluding .pac/.bwt/.sa suffixes.
 * @param[in] usage QZIP_REFER_DECODE for .pac, or QZIP_REFER_ENCODE for all three files.
 * @param[in] limits Workspace limits, or NULL for defaults.
 * @param[out] out Required destination; NULL on failure and an owned reference on success.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Release with qzip_refer_release. Loaded content is immutable and can be shared by independent contexts.
 */
QZIP_API qzip_status_t qzip_refer_load(
    const char *prefix, uint32_t usage, const qzip_option_t *limits, qzip_refer_t **out, qzip_error_t *error);

/*!
 * @brief Retain one additional reference to an immutable reference.
 *
 * @param[in] reference Live reference handle; NULL is permitted.
 * @note Reference-count updates are atomic. The caller must keep an existing reference alive during the call.
 */
QZIP_API void qzip_refer_retain(qzip_refer_t *reference);

/*!
 * @brief Release one owned reference to an immutable reference.
 *
 * @param[in] reference Owned reference handle; NULL is permitted.
 * @note The final release destroys the resource. Reference-count updates are atomic.
 */
QZIP_API void qzip_refer_release(qzip_refer_t *reference);

/*!
 * @brief Copy the packed-reference identity digest.
 *
 * @param[in] reference Loaded reference index.
 * @param[out] md5 Caller-owned buffer containing at least 16 bytes.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note The raw MD5 digest identifies reference content for legacy format compatibility.
 */
QZIP_API qzip_status_t qzip_refer_get_md5(const qzip_refer_t *reference, uint8_t md5[16], qzip_error_t *error);

/*!
 * @brief Build .pac, .bwt and .sa reference files alongside a FASTA input.
 *
 * @param[in] fasta_path FASTA path, also used as the index output prefix.
 * @param[in] limits Workspace limits, or NULL for defaults.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Existing index outputs are rejected. Failed builds may leave partial files; remove them before retrying.
 *     Serialize builders using the same prefix.
 */
QZIP_API qzip_status_t qzip_refer_build(const char *fasta_path, const qzip_option_t *limits, qzip_error_t *error);

/** @} */

/*!
 * @defgroup qzip_api_archive Archive streams and member traversal
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for usage and ownership.
 * @{
 */

/** @brief Each .qz member starts with !qzip, zero-padded to eight bytes. */
#define QZIP_FILE_MAGIC "!qzip"

/*!
 * @brief Metadata for the current QZ archive member.
 * @note Initialize with qzip_member_info_init before qzip_get_member_info.
 * Readers report QZIP_FIDELITY_UNKNOWN when no fidelity declaration exists.
 */
typedef struct qzip_member_info {
    uint32_t struct_size;      /**< Initialized structure size in bytes. */
    uint32_t codec;            /**< QZIP_CODEC_* of this member. */
    uint32_t bwt_chunk_mb;     /**< BWT chunk size of this member. */
    uint32_t fidelity;         /**< STRICT, NORMALIZE or QZIP_FIDELITY_UNKNOWN for legacy data. */

    uint64_t member_index;     /**< Zero-based archive member index. */
    uint64_t block_count;      /**< DATA blocks processed so far; final after a checked or written END. */
    uint64_t decoded_bytes;    /**< Reconstructed FASTQ bytes processed so far; final at member end. */
    uint64_t payload_bytes;    /**< DATA payload processed so far, excluding all headers. */

    char name[128];            /**< NUL-terminated member name, at most 127 bytes. */
    uint8_t version[4];        /**< QZ format version from the member header (major, minor, stage, reserved). */
    uint32_t modify_time;      /**< Member timestamp in Unix seconds, zero if unspecified. */

    /* Reference information */
    uint32_t refer_id;         /**< Reference registry ID from the member header, zero if unspecified. */
    char refer_name[128];      /**< NUL-terminated reference basename stored in the member header. */
    uint8_t refer_md5[16];     /**< MD5 of the packed reference (.pac) used for decoding. */
} qzip_member_info_t;

/*!
 * @brief Initialize a caller-owned member metadata structure.
 *
 * @param[out] info Destination structure; NULL is permitted.
 * @param[in] struct_size Allocated destination size; pass sizeof(*info).
 * @note The ABI 3 sized descriptor contract applies.
 */
QZIP_API void qzip_member_info_init(qzip_member_info_t *info, size_t struct_size);

/*!
 * @brief Open a QZ path for synchronous reading or writing.
 *
 * @param[in] path QZ archive path; writing creates or truncates the path.
 * @param[in] mode Exactly "rb" for reading or "wb" for writing.
 * @param[in] options Configuration and limits, or NULL for defaults.
 * @param[out] out Required destination; NULL on failure and an owned file handle on success.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Opens member zero and retains supplied resources. Choose one access mode per member, including a scan.
 *     Close or abort consumes the handle.
 */
QZIP_API qzip_status_t qzip_qzip_open(
    const char *path, const char *mode, const qzip_option_t *options, qzip_file_t **out, qzip_error_t *error);

/*!
 * @brief Open a QZ stream over caller-provided blocking callbacks.
 *
 * @param[in] io Initialized descriptor; its callbacks are copied and user_data is borrowed.
 * @param[in] mode Exactly "rb" or "wb".
 * @param[in] options Configuration and limits, or NULL for defaults.
 * @param[out] out Required destination; NULL on failure and an owned file handle on success.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Readers require read and writers require write. Sequential archive I/O never requires seek.
 *     Successful open with QZIP_IO_OWN transfers close responsibility; failed open leaves it with the caller.
 */
QZIP_API qzip_status_t qzip_qzip_open_io(
    const qzip_io_t *io, const char *mode, const qzip_option_t *options, qzip_file_t **out, qzip_error_t *error);

/*!
 * @brief Open a QZ archive on a caller-provided binary FILE stream at its current position.
 * @param[in] fp Open stream compatible with mode, including a pipe or standard stream in binary mode.
 * @param[in] mode Exactly "rb" or "wb".
 * @param[in] options Encoder configuration and limits, or NULL for defaults.
 * @param[out] out Caller-owned QZ handle on success; NULL on failure.
 * @param[out] error Optional diagnostic details on failure.
 * @return QZIP_OK on success or a negative status on failure.
 * @note The caller keeps fp open for the handle's lifetime. Finishing a writer checks fflush(fp).
 *     The caller remains responsible for fclose(fp) after qzip_close or qzip_abort.
 */
QZIP_API qzip_status_t qzip_qzip_open_fp(
    FILE *fp, const char *mode, const qzip_option_t *options, qzip_file_t **out, qzip_error_t *error);

/*!
 * @brief Read decoded FASTQ bytes from the current member.
 *
 * @param[in,out] file File opened for reading in byte access mode.
 * @param[out] buffer Caller-owned destination; may be NULL only when capacity is zero.
 * @param[in] capacity Maximum bytes to return.
 * @param[out] bytes_read Required transferred-byte count, including partial progress before errors.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK when data is returned, QZIP_EOF at the current member end, or a negative QZIP_E* status.
 * @note Zero capacity returns QZIP_OK with zero bytes. Use qzip_next_member after member EOF to continue the archive.
 */
QZIP_API qzip_status_t qzip_read(
    qzip_file_t *file, void *buffer, size_t capacity, size_t *bytes_read, qzip_error_t *error);

/*!
 * @brief Buffer FASTQ bytes for compression into the current member.
 *
 * @param[in,out] file File opened for writing in byte access mode.
 * @param[in] data Borrowed input bytes; may be NULL only when size is zero.
 * @param[in] size Number of input bytes.
 * @param[out] bytes_written Required accepted-byte count, including partial progress before errors.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Input may split records/lines. Zero size succeeds with zero bytes. Complete FASTQ records require LF endings;
 *     call finish/close to observe final write errors.
 */
QZIP_API qzip_status_t qzip_write(
    qzip_file_t *file, const void *data, size_t size, size_t *bytes_written, qzip_error_t *error);

/*!
 * @brief Borrow the next decoded FASTQ record from the current member.
 *
 * @param[in,out] file Reader in individual-record access mode.
 * @param[out] record Required destination for borrowed field views.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK when data is returned, QZIP_EOF at the current member end, or a negative QZIP_E* status.
 * @note Consume fields before the next read, member advance or close invalidates the view.
 */
QZIP_API qzip_status_t qzip_read_record(qzip_file_t *file, qzip_record_t *record, qzip_error_t *error);

/*!
 * @brief Copy and buffer one complete FASTQ record for compression.
 *
 * @param[in,out] file Writer in individual-record access mode.
 * @param[in] record Borrowed complete record; input fields remain unchanged.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Fidelity/limits come from the file options. Call finish/close to report final output errors.
 */
QZIP_API qzip_status_t qzip_write_record(qzip_file_t *file, const qzip_record_t *record, qzip_error_t *error);

/*!
 * @brief Read up to a requested number of records into an owned cache.
 *
 * @param[in,out] file Reader in batch access mode.
 * @param[in,out] output Destination cache; cleared once a valid batch read starts.
 * @param[in] max_records Nonzero maximum record count to return.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK when data is returned, QZIP_EOF at the current member end, or a negative QZIP_E* status.
 * @note A partial batch at member end returns QZIP_OK; the subsequent empty read returns QZIP_EOF. Failures can leave
 *     already-delivered records in output.
 */
QZIP_API qzip_status_t qzip_read_records(
    qzip_file_t *file, qzip_cache_t *output, uint64_t max_records, qzip_error_t *error);

/*!
 * @brief Encode a nonempty writable batch in place as exactly one DATA block in the current member.
 *
 * @param[in,out] file Writer in batch access mode.
 * @param[in,out] input Caller-owned cache; a nonempty batch is consumed even when the call fails.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Clear and refill the cache before reuse, or destroy it. All borrowed views expire on submission,
 *     including on validation or output failure. Final archive success requires finish/close.
 */
QZIP_API qzip_status_t qzip_write_records(qzip_file_t *file, qzip_cache_t *input, qzip_error_t *error);

/*!
 * @brief Read the next compressed block without decoding its records.
 *
 * @param[in,out] file Reader in compressed-block access mode.
 * @param[in,out] out Created reusable block. Each read invalidates views and leaves the block empty on EOF/failure.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK when data is returned, QZIP_EOF at the current member end, or a negative QZIP_E* status.
 * @note Checks framing, lengths and limits only. Success includes the block in the member totals even
 *     if the payload is corrupt. Use qzip_block_verify with QZIP_VERIFY_COMPRESSED before forwarding
 *     untrusted blocks. Decoding and deep verification already check the compressed streams.
 */
QZIP_API qzip_status_t qzip_read_block(qzip_file_t *file, qzip_block_t *out, qzip_error_t *error);

/*!
 * @brief Write a precompressed block without re-encoding its records.
 *
 * @param[in,out] file Writer in compressed-block access mode.
 * @param[in] block Borrowed compressed block; remains unchanged.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Checks structure, limits, codec configuration and reference identity. Writes payload bytes and
 *     stored checksums unchanged. Verify externally supplied blocks before writing. A reference-coded
 *     member may contain BIT2 blocks. Finalize with finish/close.
 */
QZIP_API qzip_status_t qzip_write_block(qzip_file_t *file, const qzip_block_t *block, qzip_error_t *error);

/*!
 * @brief Copy metadata for the currently selected member.
 *
 * @param[in] file Open reader or writer.
 * @param[out] info Destination initialized by qzip_member_info_init.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 */
QZIP_API qzip_status_t qzip_get_member_info(const qzip_file_t *file, qzip_member_info_t *info, qzip_error_t *error);

/*!
 * @brief Consume a fresh member through END with bounded sequential reads.
 * @param[in,out] file QZ reader positioned at the start of an unread member.
 * @param[out] error Optional initialized diagnostics.
 * @return QZIP_OK at a structurally consistent END or a negative status on failure.
 * @note Checks DATA framing, truncation and END totals. Skips payload checksums and decoding.
 *     Query qzip_get_member_info for final totals, then call
 *     qzip_next_member to validate the archive boundary. Use qzip_verify_stream on a fresh reader for integrity.
 */
QZIP_API qzip_status_t qzip_scan_member(qzip_file_t *file, qzip_error_t *error);

/*!
 * @brief Advance a reader after consuming its current member.
 *
 * @param[in,out] file Reader whose current member has no unread bytes, records or blocks.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK for the next member, QZIP_EOF at archive end, or a negative QZIP_E* status.
 * @note Invalidates borrowed record views and resets the member access mode. Unconsumed data returns QZIP_ESTATE.
 *     Missing required bytes or a missing END return QZIP_ETRUNCATED; extra bytes after the final END return
 *     QZIP_ECORRUPT. Archive EOF follows a checked final END and physical input exhaustion.
 */
QZIP_API qzip_status_t qzip_next_member(qzip_file_t *file, qzip_error_t *error);

/*!
 * @brief Name the initial empty member or start a new output member.
 *
 * @param[in,out] file Writer with an initial empty member or a previously ended member.
 * @param[in] name NUL-terminated member name containing 1..127 bytes.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Call qzip_end_member before beginning subsequent members. All members use the file codec/reference
 *     configuration. QZIP_ENCODE_TIMESTAMP records the current time once per member.
 */
QZIP_API qzip_status_t qzip_begin_member(qzip_file_t *file, const char *name, qzip_error_t *error);

/*!
 * @brief Finish the active member's DATA records and retain its pending END statistics.
 *
 * @param[in,out] file Writer with an active member at a complete FASTQ record boundary.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Incomplete FASTQ input returns QZIP_ETRUNCATED. The next qzip_begin_member writes END with
 *     MORE_MEMBERS; qzip_finish or qzip_close writes the final END. An empty member has zero DATA blocks.
 */
QZIP_API qzip_status_t qzip_end_member(qzip_file_t *file, qzip_error_t *error);

/*!
 * @brief Compress complete buffered records and flush the underlying output.
 *
 * @param[in,out] file Open file; writers keep their active member available for more input.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note An incomplete byte-stream record or pending END may stay buffered. Use finish/close for final success.
 */
QZIP_API qzip_status_t qzip_flush(qzip_file_t *file, qzip_error_t *error);

/*!
 * @brief Finalize and flush a writer without releasing its handle.
 *
 * @param[in,out] file Open file to finish.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Writes the final END and reports output or flush failures. Finishing an already-finished writer is
 *     idempotent; a reader returns success without decoding unread content. Further writes return QZIP_ESTATE.
 */
QZIP_API qzip_status_t qzip_finish(qzip_file_t *file, qzip_error_t *error);

/*!
 * @brief Finalize a writer, close owned I/O and release the file handle.
 *
 * @param[in] file Owned open file handle; consumed even if the call fails.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Error details remain in error after handle destruction. Closing a reader does not validate unread archive
 *     content.
 */
QZIP_API qzip_status_t qzip_close(qzip_file_t *file, qzip_error_t *error);

/*!
 * @brief Release a file without finalizing an unfinished output member.
 *
 * @param[in] file Owned file handle; NULL is permitted.
 * @note Consumes the handle and closes owned I/O. An incomplete output path is left in place; no finalization errors
 *     are reported.
 */
QZIP_API void qzip_abort(qzip_file_t *file);

/** @} */

/*!
 * @defgroup qzip_api_operations Whole-file operations and stream verification
 * @details See docs/SDK_EN.md or docs/SDK_ZH.md for usage and ownership.
 * @{
 */

/*!
 * @brief Compress a FASTQ input path into a newly created QZ archive.
 *
 * @param[in] input FASTQ path; .gz/.bz2 suffixes select compressed input.
 * @param[in] output QZ destination path, which must not already exist.
 * @param[in] options Encoder configuration and limits, or NULL for defaults.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note On failure, removes its newly created output. Does not overwrite existing paths.
 * @note Workers compress blocks independently. The writer preserves FASTQ input order.
 *     Even with one worker, the call joins the reader, worker and writer threads before returning.
 */
QZIP_API qzip_status_t qzip_compress_file(
    const char *input, const char *output, const qzip_option_t *options, qzip_error_t *error);

/*!
 * @brief Restore a single-member QZ archive into a newly created FASTQ path.
 *
 * @param[in] input Single-member QZ archive path.
 * @param[in] output New FASTQ path; .gz/.bz2 suffixes select compressed output.
 * @param[in] options Decoder resources and limits, or NULL for defaults.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Multi-member input returns QZIP_EUNSUPPORTED; use the member APIs instead. Existing paths are rejected and a
 *     newly created output is removed on failure.
 * @note Workers decode blocks independently. The writer preserves archive block and record order.
 *     Even with one worker, the call joins the reader, worker and writer threads before returning.
 */
QZIP_API qzip_status_t qzip_decompress_file(
    const char *input, const char *output, const qzip_option_t *options, qzip_error_t *error);

/*!
 * @brief Verify every member and block in a QZ archive.
 *
 * @param[in] path QZ archive to check.
 * @param[in] flags Nonzero bitwise OR of the QZIP_VERIFY_* checks.
 * @param[in] options Decoder resources and limits, or NULL for defaults.
 * @param[out] report Initialized report receiving this operation's counters, or NULL.
 * @param[out] error Initialized caller-owned diagnostics, or NULL to omit details; meaningful on failure.
 * @return QZIP_OK on success; a negative QZIP_E* status on failure.
 * @note Workers check blocks independently. Decoded reference checks require a matching reference index.
 *     The call joins the reader and all workers before returning.
 * @note This call replaces the report counters. Failures are reported in input order and the counters
 *     cover only the verified prefix.
 */
QZIP_API qzip_status_t qzip_verify_file(
    const char *path, uint32_t flags, const qzip_option_t *options, qzip_verify_report_t *report, qzip_error_t *error);

/*!
 * @brief Verify every member of a freshly opened QZ reader using sequential reads.
 * @param[in,out] reader Reader at the start of its first member, with no bytes, records or blocks delivered.
 * @param[in] flags Nonzero combination of QZIP_VERIFY_STRUCTURE, QZIP_VERIFY_COMPRESSED and QZIP_VERIFY_DECODED.
 * @param[out] report Initialized report to receive totals for this call, or NULL.
 * @param[out] error Optional diagnostic details on failure.
 * @return QZIP_OK after the final END and physical EOF; QZIP_ESTATE for a writer or partially consumed reader;
 *     another negative status on failure.
 * @note Consumes the archive. The caller closes the reader. On failure report counts the verified prefix.
 */
QZIP_API qzip_status_t qzip_verify_stream(
    qzip_file_t *reader, uint32_t flags, qzip_verify_report_t *report, qzip_error_t *error);

/** @} */

#ifdef __cplusplus
}
#endif

#endif //QZIPLIB_QZIP_H_
