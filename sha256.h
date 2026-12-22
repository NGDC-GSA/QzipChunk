/*************************************************************************
    > File Name: sha256.h
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#ifndef QCHUNK_SHA256_H
#define QCHUNK_SHA256_H

#include <stddef.h>
#include <stdint.h>


/*!
 * @brief Caller-owned incremental SHA-256 state for one file.
 * @note Initialize before the first update. A single writer owns the state through
 *     finalization. No input buffer is retained and no separate cleanup is required.
 */
typedef struct {
    uint64_t len;    /**< Bytes processed, converted to the original bit length during padding. */
    uint32_t h[8];   /**< Chaining words after processing complete 64-byte blocks. */
    uint8_t buf[64]; /**< Partial block between updates and scratch space for final padding. */
} sha256_t;


/*!
 * @brief Start a new digest, discarding any previous state.
 *
 * @param[out] s Caller-provided storage for one SHA-256 computation.
 */
void sha256_init(sha256_t *s);

/*!
 * @brief Append bytes in stream order to an unfinished digest.
 *
 * @param[in,out] s Initialized state that has not been finalized.
 * @param[in] data Source bytes borrowed for this call. NULL is valid when len is zero.
 * @param[in] len Number of input bytes to consume.
 */
void sha256_update(sha256_t *s, const void *data, size_t len);

/*!
 * @brief Pad the final block and emit the binary digest in big-endian order.
 *
 * @param[in,out] s Initialized state consumed by finalization. Call sha256_init before reuse.
 * @param[out] md Separate caller-owned buffer for the 32 digest bytes.
 */
void sha256_sum(sha256_t *s, uint8_t *md);

#endif //QCHUNK_SHA256_H
