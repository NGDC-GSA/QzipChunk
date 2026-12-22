/*************************************************************************
    > File Name: output.h
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#ifndef QCHUNK_OUTPUT_H
#define QCHUNK_OUTPUT_H

#include "chunk.h"

#include "sha256.h"

#define SHA256_HEX_SIZE 65


/*!
 * @brief State owned by a single writer staging a QZ archive or JSON manifest.
 * @note Zero-initialize before opening. Keep the structure at a stable address while
 *     the SDK borrows it for callbacks. Call output_destroy once on every exit path.
 */
typedef struct {
    const char *path;    /**< Borrowed final pathname, valid until publication or cleanup. */
    char temp[PATH_MAX]; /**< Owned staging pathname, empty after successful publication. */
    FILE *fp;            /**< Owned binary stream for direct JSON writes or SDK callbacks. */
    qzip_file_t *writer; /**< Owned QZ writer borrowing the stream, NULL for JSON output. */
    char *sha256;        /**< Borrowed hex digest buffer, or NULL when hashing is disabled. */
    sha256_t digest;     /**< Incremental hash of QZ bytes accepted by the stream when enabled. */
} output_t;


/*!
 * @brief Create a private .part file in the destination directory and open its stream.
 *
 * @param[in,out] out Zero-initialized output state. Clean it up even if opening fails.
 * @param[in] path Unused final pathname borrowed through publication or cleanup.
 * @param[out] error Caller-owned diagnostic for a path or file creation error.
 * @return 0 with an open stream, or -1 on failure.
 */
int output_open(output_t *out, const char *path, qzip_error_t *error);

/*!
 * @brief Attach a QZ writer to the open stream and begin one archive member.
 *
 * @param[in,out] out Open output with no active writer or previous writes.
 * @param[in] options Initialized SDK options for the archive.
 * @param[in] member NUL-terminated original FASTQ basename to store in the member header.
 * @param[out] sha256 Optional SHA256_HEX_SIZE-byte buffer retained until publication.
 *     Pass NULL to disable hashing. Read the digest only after output_publish succeeds.
 * @param[out] error Initialized caller-owned diagnostic for an SDK failure.
 * @return 0 with an active member, or -1 on failure.
 */
int output_begin(output_t *out, const qzip_option_t *options, const char *member,
                 char *sha256, qzip_error_t *error);

/*!
 * @brief Finish the optional QZ member and digest, close the stream and publish exclusively.
 *
 * @param[in,out] out Staged output with all DATA blocks or JSON bytes written.
 * @param[out] error Initialized caller-owned diagnostic for a close or publication error.
 * @return 0 if the final path was installed, or -1 on failure or cancellation.
 * @note Never retry publication on the same state. A failed close can consume a handle.
 */
int output_publish(output_t *out, qzip_error_t *error);

/*!
 * @brief Abort any remaining writer, close the stream and remove the unpublished file.
 *
 * @param[in,out] out Caller-owned state at any stage, including partial initialization.
 * @note Published files and borrowed buffers are preserved. Reinitialize before reuse.
 */
void output_destroy(output_t *out);

#endif //QCHUNK_OUTPUT_H
