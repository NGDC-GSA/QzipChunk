/*************************************************************************
    > File Name: merge.c
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#include "chunk.h"
#include "output.h"

#include <string.h>
#include <time.h>


/*! @typedef merge_t
  @abstract Only the expected file is opened. Later arrivals stay on disk.
  @field first   Original member configuration, also used by the final writer.
  @field ctx     Keep verification limits in sync with the reader for blocks over 256 MiB.
  @field block   DATA retained until all checks on this file have succeeded.
  @field probe   Separate scratch block for checking END without invalidating DATA.
 */
typedef struct {
    const args_t *args;
    char prefix[MEMBER_SIZE];
    qzip_member_info_t first;
    qzip_ctx_t *ctx;
    qzip_block_t *block;
    qzip_block_t *probe;
    output_t out;
} merge_t;


/*! @brief Scan for a prefix even if the first visible file is the terminator. Once
 * known, use direct lookups on the fast path. Rescan while waiting and before
 * publication so a directory holding two different transfers cannot succeed.
 */
static int merge_wait(merge_t *merge, uint64_t next, char path[PATH_MAX], qzip_error_t *error)
{
    const struct timespec delay = {0, 200000000};
    const char *dir = merge->args->dir;
    char name[CHUNK_NAME_SIZE];
    unsigned polls = 0;

    while (!chunk_cancelled) {
        /* Avoid walking a large directory on every 200 ms lookup. */
        if ((!*merge->prefix || (polls && polls % 5 == 0)) && chunk_scan(dir, merge->prefix, 0, error))
            return -1;

        if (*merge->prefix) {
            chunk_name(name, merge->prefix, next);
            if (chunk_path(path, dir, name, error))
                return -1;

            int received = chunk_received(path, error);
            if (received)
                return received > 0 ? 0 : -1;
        }
        if (!polls)
            fprintf(stderr, "[merge] waiting for chunk %05" PRIu64 " in %s\n", next, dir);

        polls++;
        nanosleep(&delay, NULL);
    }
    return -1;
}


/*! @brief The SDK checks each member locally. Compare the headers across files as
 * well, including the terminal member, which has no DATA to pass to write_block.
 */
static int merge_check_member(merge_t *merge, qzip_file_t *reader, qzip_error_t *error)
{
    qzip_member_info_t info;
    qzip_member_info_t *first = &merge->first;
    char prefix[MEMBER_SIZE];

    qzip_member_info_init(&info, sizeof(info));
    if (qzip_get_member_info(reader, &info, error) != QZIP_OK)
        return -1;

    if (!first->struct_size) {
        if (chunk_prefix(info.name, prefix, error))
            return -1;

        if (strcmp(prefix, merge->prefix))
            return chunk_error(error, "member name '%s' does not match the transfer prefix", info.name);

        if (info.codec != QZIP_CODEC_BIT2 && info.codec != QZIP_CODEC_BWT)
            return chunk_error(error, "unsupported member codec (expected BIT2 or BWT)");

        *first = info;
    }
    else if (strcmp(first->name, info.name) || first->codec != info.codec ||
            first->bwt_chunk_mb != info.bwt_chunk_mb || first->fidelity != info.fidelity ||
            first->refer_id != info.refer_id || strcmp(first->refer_name, info.refer_name) ||
            memcmp(first->refer_md5, info.refer_md5, sizeof(info.refer_md5))) {
        return chunk_error(error, "inconsistent QZ member name, codec settings or reference metadata");
    }
    return 0;
}


/*! @brief Validate an entire independent archive before appending anything.
 *  @param[out] terminal Set only by an empty member with a checked final END and physical EOF.
 */
static int merge_read(merge_t *merge, const char *path, int *terminal, qzip_error_t *error)
{
    qzip_file_t *reader = NULL;
    qzip_status_t status;

    if (qzip_qzip_open(path, "rb", &merge->args->options, &reader, error) != QZIP_OK)
        return -1;
    if (merge_check_member(merge, reader, error))
        goto fail;

    status = qzip_read_block(reader, merge->block, error);
    *terminal = status == QZIP_EOF;
    if (status == QZIP_OK) {
        /* ABI 3 reads and writes compressed streams without checking their MD5s. */
        if (qzip_block_verify(merge->ctx, merge->block, NULL, QZIP_VERIFY_COMPRESSED, NULL, error) != QZIP_OK)
            goto fail;

        /* A read returning EOF clears its destination. Never probe on block. */
        status = qzip_read_block(reader, merge->probe, error);
        if (status == QZIP_OK) {
            chunk_error(error, "more than one DATA block");
            goto fail;
        }
    }
    if (status != QZIP_EOF)
        goto fail;
    status = qzip_next_member(reader, error);
    if (status != QZIP_EOF) {
        if (status == QZIP_OK)
            chunk_error(error, "more than one archive member");
        goto fail;
    }
    return qzip_close(reader, error) == QZIP_OK ? 0 : -1;

fail:
    qzip_abort(reader);
    return -1;
}


int chunk_merge(const args_t *args, qzip_error_t *error)
{
    merge_t merge = {0};
    char name[CHUNK_NAME_SIZE], path[PATH_MAX];
    uint64_t next = 1;
    int terminal, result = -1;

    merge.args = args;
    if (chunk_check_new(args->output, error) ||
        qzip_ctx_create(&args->options, &merge.ctx, error) != QZIP_OK ||
        qzip_block_create(&merge.block, error) != QZIP_OK ||
        qzip_block_create(&merge.probe, error) != QZIP_OK)
        goto cleanup;

    while (!chunk_cancelled) {
        if (merge_wait(&merge, next, path, error))
            goto cleanup;

        chunk_name(name, merge.prefix, next);
        qzip_error_t detail;
        qzip_error_init(&detail, sizeof(detail));
        if (merge_read(&merge, path, &terminal, &detail)) {
            chunk_error(error, "%s: %s", name, detail.message);
            goto cleanup;
        }

        /* One writer owns the cumulative END counters, even for empty input. */
        if (next == 1) {
            qzip_option_t options = args->options;
            options.codec = merge.first.codec;
            options.bwt_chunk_mb = merge.first.bwt_chunk_mb;
            if (output_open(&merge.out, args->output, error) ||
                output_begin(&merge.out, &options, merge.first.name, NULL, error))
                goto cleanup;
        }
        if (terminal) {
            if (chunk_scan(args->dir, merge.prefix, 0, error) || output_publish(&merge.out, error))
                goto cleanup;
            fprintf(stderr, "[merge] published %s (%" PRIu64 " DATA blocks)\n", args->output, next-1);
            result = 0;
            break;
        }
        if (qzip_write_block(merge.out.writer, merge.block, &detail) != QZIP_OK) {
            chunk_error(error, "cannot append %s: %s", name, detail.message);
            goto cleanup;
        }
        fprintf(stderr, "[merge] appended %s\n", name);
        if (next == UINT64_MAX) {
            chunk_error(error, "missing number for terminal chunk");
            goto cleanup;
        }
        next++;
    }

cleanup:
    output_destroy(&merge.out);
    qzip_block_destroy(merge.probe);
    qzip_block_destroy(merge.block);
    qzip_ctx_destroy(merge.ctx);
    return result;
}
