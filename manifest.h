/*************************************************************************
    > File Name: manifest.h
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#ifndef QCHUNK_MANIFEST_H
#define QCHUNK_MANIFEST_H

#include "output.h"


/*!
 * @brief Manifest-owned metadata for one DATA file, independent of its reusable cache.
 * @note The reader links entries in input order. Only the assigned worker writes sha256
 *     and published. The coordinator reads those fields after all workers have joined.
 */
typedef struct chunk_info_t {
    uint64_t number;              /**< One-based DATA number assigned by the reader. */
    uint64_t records;             /**< Complete FASTQ records in the batch. */
    uint64_t bytes;               /**< Uncompressed FASTQ byte count, including line endings. */
    char sha256[SHA256_HEX_SIZE]; /**< Lowercase hex digest of the entire QZ file, including END. */
    int published;                /**< Nonzero once the final filename and digest are ready. */
    struct chunk_info_t *next;    /**< Next entry in input order, or NULL at the tail. */
} chunk_info_t;


/*!
 * @brief Ordered DATA entries and totals for one transfer, excluding the terminal file.
 * @note Zero-initialize before assigning the names. The manifest owns its list until
 *     manifest_destroy and borrows the original basename through publication.
 */
typedef struct {
    const char *member;       /**< Original FASTQ basename borrowed from the input path. */
    char prefix[MEMBER_SIZE]; /**< Common prefix used to reconstruct numbered filenames. */
    char path[PATH_MAX];      /**< Destination path of manifest.json. */
    uint64_t count;           /**< Number of DATA entries allocated so far. */
    uint64_t records;         /**< Total FASTQ records across those entries. */
    chunk_info_t *head;       /**< First entry, or NULL for an empty transfer. */
    chunk_info_t *tail;       /**< Last entry for constant-time append, or NULL when empty. */
} manifest_t;


/*!
 * @brief Assign the next DATA number and append the batch counts in input order.
 *
 * @param[in,out] manifest Reader-managed list and running counters.
 * @param[in] cache Nonempty batch of complete records. Only its counts are copied.
 * @param[out] error Caller-owned diagnostic for an empty batch, overflow or allocation failure.
 * @return A borrowed entry valid until manifest_destroy, or NULL on failure.
 * @note The reader reserves one additional sequence number for the terminal archive.
 */
chunk_info_t *manifest_append(manifest_t *manifest, const qzip_cache_t *cache, qzip_error_t *error);

/*!
 * @brief Write and exclusively publish the JSON manifest after all workers have joined.
 *
 * @param[in] manifest Completed list with a published file and digest for every entry.
 * @param[out] error Caller-owned diagnostic for a missing publication or output failure.
 * @return 0 on publication, or -1 on failure or cancellation.
 * @note The list may be empty. DATA files are never reopened and may already have been sent.
 */
int manifest_publish(const manifest_t *manifest, qzip_error_t *error);

/*!
 * @brief Free all entries after the reader and workers have stopped using the list.
 *
 * @param[in,out] manifest Caller-owned manifest, possibly only partially populated.
 * @note All entry pointers become invalid. Zero-initialize the structure before reuse.
 */
void manifest_destroy(manifest_t *manifest);

#endif //QCHUNK_MANIFEST_H
