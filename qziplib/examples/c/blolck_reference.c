/* Compress and restore one FASTQ record with a reference index. */
#include <stdio.h>
#include <string.h>
#include <qzip.h>

int main(int argc, char **argv)
{
    /* This read is a slice of examples/data/reference.fa. */
    const char sequence[] = "AGTGCGGCATCGGTTCTTGAAAACCGGGAACGGCCGCTCACGTTGGGATTGGTCCATCAC"
                            "AAACAAGATCTCAGAACATTCGGACGGAGTTGTTAGGAGTTGCACCCGATCAAGTGGGCT";
    char quality[sizeof(sequence) - 1];
    const qzip_record_t input_record = {
        .name = {"@refer:1", sizeof("@refer:1") - 1},
        .sequence = {sequence, sizeof(sequence) - 1},
        .plus = {"+", 1},
        .quality = {quality, sizeof(quality)},
    };
    qzip_record_t output_record;
    qzip_option_t encode_options, decode_options;
    qzip_error_t error;
    qzip_status_t status;
    qzip_refer_t *encode_reference = NULL;
    qzip_refer_t *decode_reference = NULL;
    qzip_ctx_t *encoder = NULL;
    qzip_ctx_t *decoder = NULL;
    qzip_cache_t *input = NULL;
    qzip_cache_t *output = NULL;
    qzip_block_t *block = NULL;

    if (argc != 2) {
        fprintf(stderr, "Usage: %s reference.fa\n", argv[0]);
        return 2;
    }
    memset(quality, 'I', sizeof(quality));
    qzip_error_init(&error, sizeof(error));
    status = qzip_option_init(&encode_options, sizeof(encode_options));
    if (status == QZIP_OK)
        status = qzip_option_init(&decode_options, sizeof(decode_options));
    if (status != QZIP_OK)
        goto cleanup;

    /* Build .pac, .bwt and .sa with the FASTA path as their prefix. */
    status = qzip_refer_build(argv[1], NULL, &error);
    if (status == QZIP_OK)
        status = qzip_refer_load(argv[1], QZIP_REFER_ENCODE, NULL, &encode_reference, &error);
    if (status != QZIP_OK)
        goto cleanup;

    encode_options.codec = QZIP_CODEC_REFERENCE;
    encode_options.reference = encode_reference;
    status = qzip_ctx_create(&encode_options, &encoder, &error);
    if (status == QZIP_OK)
        status = qzip_cache_create(NULL, &input, &error);
    if (status == QZIP_OK)
        status = qzip_block_create(&block, &error);
    if (status == QZIP_OK)
        status = qzip_cache_append(input, &input_record, &error);
    if (status == QZIP_OK)
        status = qzip_block_compress(encoder, input, block, &error);
    if (status != QZIP_OK)
        goto cleanup;

    /* Decoding takes its codec from the block and loads only the matching .pac. */
    status = qzip_refer_load(argv[1], QZIP_REFER_DECODE, NULL, &decode_reference, &error);
    if (status != QZIP_OK)
        goto cleanup;

    decode_options.reference = decode_reference;
    status = qzip_ctx_create(&decode_options, &decoder, &error);
    if (status == QZIP_OK)
        status = qzip_cache_create(NULL, &output, &error);
    if (status == QZIP_OK)
        status = qzip_block_verify(decoder, block, QZIP_VERIFY_COMPRESSED | QZIP_VERIFY_DECODED, NULL, &error);
    if (status == QZIP_OK)
        status = qzip_block_decompress(decoder, block, output, &error);
    if (status == QZIP_OK)
        status = qzip_cache_get(output, 0, &output_record, &error);
    if (status != QZIP_OK)
        goto cleanup;

    if (printf("%.*s\n%.*s\n%.*s\n%.*s\n", (int)output_record.name.size, output_record.name.data,
            (int)output_record.sequence.size, output_record.sequence.data, (int)output_record.plus.size,
            output_record.plus.data, (int)output_record.quality.size, output_record.quality.data) < 0 ||
        fflush(stdout) == EOF) {
        status = QZIP_EIO;
        snprintf(error.message, sizeof(error.message), "Could not write restored FASTQ to stdout");
    }

cleanup:
    if (status != QZIP_OK)
        fprintf(stderr, "%s: %s\n", qzip_status_string(status), error.message);

    qzip_block_destroy(block);
    qzip_cache_destroy(output);
    qzip_cache_destroy(input);
    qzip_ctx_destroy(decoder);
    qzip_ctx_destroy(encoder);
    qzip_refer_release(decode_reference);
    qzip_refer_release(encode_reference);
    return status == QZIP_OK ? 0 : 1;
}
