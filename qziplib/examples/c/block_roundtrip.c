/* Compress and restore one FASTQ record entirely in memory. */
#include <stdio.h>
#include <qzip.h>

int main(void)
{
    const qzip_record_t input_record = {
        .name = {"@example:1", 10},
        .sequence = {"ACGTN", 5},
        .plus = {"+", 1},
        .quality = {"IIIII", 5},
    };
    qzip_record_t output_record;
    qzip_option_t options;
    qzip_error_t error;
    qzip_status_t status;
    qzip_ctx_t *ctx = NULL;
    qzip_cache_t *input = NULL;
    qzip_cache_t *output = NULL;
    qzip_block_t *block = NULL;

    qzip_error_init(&error, sizeof(error));
    status = qzip_option_init(&options, sizeof(options));
    if (status != QZIP_OK) {
        goto cleanup;
    }
    options.codec = QZIP_CODEC_BIT2;

    /* Keep the context and caches for reuse across subsequent blocks. */
    status = qzip_ctx_create(&options, &ctx, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    status = qzip_cache_create(&options, &input, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    status = qzip_cache_create(&options, &output, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    status = qzip_block_create(&block, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    /* Append copies the fields; compression consumes the writable cache. */
    status = qzip_cache_append(input, &input_record, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    status = qzip_block_compress(ctx, input, block, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    status = qzip_block_verify(ctx, block, QZIP_VERIFY_COMPRESSED | QZIP_VERIFY_DECODED, NULL, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    status = qzip_block_decompress(ctx, block, output, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    /* The returned view borrows storage from the output cache. */
    status = qzip_cache_get(output, 0, &output_record, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    if (printf("%.*s\n%.*s\n%.*s\n%.*s\n", (int)output_record.name.size, output_record.name.data,
            (int)output_record.sequence.size, output_record.sequence.data, (int)output_record.plus.size,
            output_record.plus.data, (int)output_record.quality.size, output_record.quality.data) < 0) {
        status = QZIP_EIO;
    }

cleanup:
    if (status != QZIP_OK) {
        fprintf(stderr, "%s: %s\n", qzip_status_string(status), error.message);
    }

    /* Destruction accepts NULL, so one cleanup path also handles partial setup. */
    qzip_block_destroy(block);
    qzip_cache_destroy(output);
    qzip_cache_destroy(input);
    qzip_ctx_destroy(ctx);
    return status == QZIP_OK ? 0 : 1;
}
