/* Follow Qzip's synchronous cache -> block -> file processing pattern. */
#include <stdio.h>
#include <qzip.h>

/* Verify through the same public block API available to a custom application pipeline. */

static qzip_status_t verify_blocks(
    const char *path, const qzip_option_t *options, qzip_ctx_t *ctx, qzip_block_t *block, qzip_cache_t *cache,
    qzip_verify_report_t *report, qzip_error_t *error)
{
    qzip_file_t *file = NULL;
    qzip_status_t status = qzip_qzip_open(path, "rb", options, &file, error);

    while (status == QZIP_OK) {
        status = qzip_read_block(file, block, error);
        if (status == QZIP_EOF) {
            status = qzip_next_member(file, error);
            if (status == QZIP_EOF) {
                status = QZIP_OK;
                break;
            }
            continue;
        }
        if (status == QZIP_OK)
            status = qzip_block_verify(ctx, block, cache, QZIP_VERIFY_DECODED, report, error);
    }
    if (status == QZIP_OK)
        return qzip_close(file, error);
    qzip_abort(file);

    return status;
}

int main(int argc, char **argv)
{
    qzip_option_t options;
    qzip_error_t error;
    qzip_verify_report_t report;
    qzip_fastq_t *fastq = NULL;
    qzip_file_t *archive = NULL;
    qzip_ctx_t *ctx = NULL;
    qzip_cache_t *cache = NULL;
    qzip_block_t *block = NULL;
    qzip_status_t status;

    if (argc != 4) {
        fprintf(stderr, "Usage: %s input.fastq archive.qz restored.fastq\n", argv[0]);
        return 2;
    }
    qzip_error_init(&error, sizeof(error));
    qzip_verify_report_init(&report, sizeof(report));
    qzip_option_init(&options, sizeof(options));
    options.codec = QZIP_CODEC_BIT2;
    options.target_block_bytes = UINT64_C(32) << 20;
    options.bwt_chunk_mb = 32; /* Used when codec is QZIP_CODEC_BWT. */

    status = qzip_ctx_create(&options, &ctx, &error);
    if (status == QZIP_OK)
        status = qzip_cache_create(&options, &cache, &error);
    if (status == QZIP_OK)
        status = qzip_block_create(&block, &error);
    if (status == QZIP_OK)
        status = qzip_fastq_open(argv[1], "rb", &options, &fastq, &error);
    if (status == QZIP_OK)
        status = qzip_qzip_open(argv[2], "wb", &options, &archive, &error);
    if (status != QZIP_OK)
        goto cleanup;

    /* Keep the output block across batches after each synchronous write completes. */
    while ((status = qzip_fastq_read_cache(fastq, cache, &error)) == QZIP_OK) {
        status = qzip_block_compress(ctx, cache, block, &error);
        if (status == QZIP_OK)
            status = qzip_write_block(archive, block, &error);
        if (status != QZIP_OK)
            goto cleanup;
    }
    if (status != QZIP_EOF)
        goto cleanup;
    status = qzip_fastq_close(fastq, &error);
    fastq = NULL;
    if (status != QZIP_OK)
        goto cleanup;
    status = qzip_close(archive, &error);
    archive = NULL;
    if (status != QZIP_OK)
        goto cleanup;

    /* Validate uses the same block decoder for deep content checks. */
    status = verify_blocks(argv[2], &options, ctx, block, cache, &report, &error);
    if (status != QZIP_OK)
        goto cleanup;
    status = qzip_qzip_open(argv[2], "rb", &options, &archive, &error);
    if (status == QZIP_OK)
        status = qzip_fastq_open(argv[3], "wb", &options, &fastq, &error);
    if (status != QZIP_OK)
        goto cleanup;

    /* Decode: read one QZ block, decode its cache, write FASTQ records. */
    for (;;) {
        status = qzip_read_block(archive, block, &error);
        if (status == QZIP_EOF) {
            status = qzip_next_member(archive, &error);
            if (status == QZIP_EOF) {
                status = QZIP_OK;
                break;
            }
            if (status != QZIP_OK)
                goto cleanup;
            continue;
        }
        if (status == QZIP_OK)
            status = qzip_block_decompress(ctx, block, cache, &error);
        if (status == QZIP_OK)
            status = qzip_fastq_write_cache(fastq, cache, &error);
        if (status != QZIP_OK)
            goto cleanup;
    }
    status = qzip_fastq_close(fastq, &error);
    fastq = NULL;
    if (status != QZIP_OK)
        goto cleanup;
    status = qzip_close(archive, &error);
    archive = NULL;

cleanup:
    qzip_block_destroy(block);
    qzip_fastq_abort(fastq);
    qzip_abort(archive);
    qzip_cache_destroy(cache);
    qzip_ctx_destroy(ctx);
    if (status != QZIP_OK) {
        fprintf(stderr, "%s: %s\n", qzip_status_string(status), error.message);
        return 1;
    }
    return 0;
}
