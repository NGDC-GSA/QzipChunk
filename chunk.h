/*************************************************************************
    > File Name: chunk.h
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#ifndef QCHUNK_CHUNK_H
#define QCHUNK_CHUNK_H

#include "params.h"

#include <inttypes.h>
#include <limits.h>
#include <signal.h>

#define MEMBER_SIZE 128
#define CHUNK_NAME_SIZE (MEMBER_SIZE + 24)  /* '-' + 20 decimal digits + ".qz" */
#define MANIFEST_NAME "manifest.json"

/** @brief Zero while running, or the signal number requesting cancellation. */
extern volatile sig_atomic_t chunk_cancelled;


/*!
 * @brief Format an application or file system error into the caller's message buffer.
 *
 * @param[out] error Non-NULL diagnostic. Only the message field is replaced.
 * @param[in] format NUL-terminated printf format string.
 * @param[in] ... Arguments matching the format string.
 * @return Always -1 so the caller can propagate the failure directly.
 * @note Long messages are truncated to fit the diagnostic buffer.
 */
int chunk_error(qzip_error_t *error, const char *format, ...);

/*!
 * @brief Locate the final path component without modifying the path.
 *
 * @param[in] path NUL-terminated path. Windows also accepts backslashes and drive prefixes.
 * @return A borrowed pointer into path, pointing at the NUL byte for a trailing separator.
 */
const char *chunk_basename(const char *path);

/*!
 * @brief Strip an optional .gz suffix and then .fastq or .fq to form a transfer prefix.
 *
 * @param[in] name Original FASTQ basename, shorter than MEMBER_SIZE bytes.
 * @param[out] prefix Separate MEMBER_SIZE-byte buffer for the NUL-terminated result.
 * @param[out] error Caller-owned diagnostic for an invalid or oversized name.
 * @return 0 on success, or -1 if the name is invalid or would yield an empty, "." or ".." prefix.
 */
int chunk_prefix(const char *name, char prefix[MEMBER_SIZE], qzip_error_t *error);

/*!
 * @brief Format a DATA or terminal filename with at least five decimal digits.
 *
 * @param[out] name CHUNK_NAME_SIZE-byte buffer for the NUL-terminated filename.
 * @param[in] prefix Valid transfer prefix shorter than MEMBER_SIZE bytes.
 * @param[in] number One-based sequence number. Values above 99999 retain every digit.
 */
void chunk_name(char name[CHUNK_NAME_SIZE], const char *prefix, uint64_t number);

/*!
 * @brief Join a directory and a basename with a slash.
 *
 * @param[out] path Separate PATH_MAX-byte buffer. Use the result only on success.
 * @param[in] dir NUL-terminated directory path.
 * @param[in] name Basename of a numbered file or the manifest.
 * @param[out] error Caller-owned diagnostic for a formatting or length error.
 * @return 0 on success, or -1 if the complete path cannot be stored.
 */
int chunk_path(char path[PATH_MAX], const char *dir, const char *name, qzip_error_t *error);

/*!
 * @brief Check that a proposed output name is unused, including by a dangling link.
 *
 * @param[in] path Destination path to inspect.
 * @param[out] error Caller-owned diagnostic for an existing entry or lookup failure.
 * @return 0 if the path is absent, or -1 otherwise.
 * @note This check does not reserve the name. Publication must still be exclusive.
 */
int chunk_check_new(const char *path, qzip_error_t *error);

/*!
 * @brief Check whether a numbered file has arrived without opening it.
 *
 * @param[in] path Expected final pathname in the receive directory.
 * @param[out] error Caller-owned diagnostic for an invalid entry or lookup failure.
 * @return 1 for a regular file, 0 if absent, or -1 on failure.
 * @note Symbolic links and Windows reparse points are rejected.
 */
int chunk_received(const char *path, qzip_error_t *error);

/*!
 * @brief Inspect numbered filenames for a previous or conflicting transfer.
 *
 * @param[in] dir Existing send or receive directory.
 * @param[in,out] prefix MEMBER_SIZE-byte buffer. For merge, start empty and retain the first
 *     prefix found across scans. An empty scan leaves it unchanged.
 * @param[in] encoding Nonzero to reject any numbered file. Zero to require a single prefix
 *     and valid one-based numbers while allowing gaps.
 * @param[out] error Caller-owned diagnostic for a directory or filename error.
 * @return 0 after a successful scan, or -1 on failure or cancellation.
 */
int chunk_scan(const char *dir, char prefix[MEMBER_SIZE], int encoding, qzip_error_t *error);

/*!
 * @brief Encode plain or gzip-compressed FASTQ into independently transferable QZ files.
 *
 * @param[in] args Validated encode options with an existing send directory. Keep the options
 *     and borrowed paths valid until all reader and worker threads have finished.
 * @param[out] error Initialized caller-owned diagnostic for an input, worker or publication error.
 * @return 0 after publishing the manifest and terminal member, or -1 on failure or cancellation.
 * @note Completed DATA files may be moved immediately. Failure leaves published files in place.
 */
int chunk_encode(const args_t *args, qzip_error_t *error);

/*!
 * @brief Validate numbered archives in order and append their DATA blocks without decoding.
 *
 * @param[in] args Validated merge options with an existing receive directory and unused output path.
 * @param[out] error Initialized caller-owned diagnostic for an input or publication error.
 * @return 0 once the empty terminal member is accepted and the output is published, or -1 on
 *     failure or cancellation.
 * @note A missing number blocks the merge until it arrives or cancellation is requested.
 *     The caller retains ownership of all input files and paths.
 */
int chunk_merge(const args_t *args, qzip_error_t *error);

#endif //QCHUNK_CHUNK_H
