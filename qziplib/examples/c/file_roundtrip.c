/* Convert a FASTQ file to QZ, verify it, then restore the FASTQ file. */
#include <inttypes.h>
#include <stdio.h>
#include <qzip.h>

int main(int argc, char **argv)
{
    qzip_option_t options;
    qzip_error_t error;
    qzip_verify_report_t report;
    qzip_status_t status;

    if (argc != 4) {
        fprintf(stderr, "Usage: %s input.fastq compressed.qz restored.fastq\n", argv[0]);
        return 2;
    }

    qzip_error_init(&error, sizeof(error));
    qzip_verify_report_init(&report, sizeof(report));
    status = qzip_option_init(&options, sizeof(options));
    if (status != QZIP_OK) {
        goto failure;
    }
    options.codec = QZIP_CODEC_BIT2;
    options.thread_count = 4; /* Each whole-file operation uses four independent block workers. */

    /* These convenience functions create outputs exclusively: no overwrites. */
    status = qzip_compress_file(argv[1], argv[2], &options, &error);
    if (status != QZIP_OK) {
        goto failure;
    }

    status = qzip_verify_file(argv[2], QZIP_VERIFY_COMPRESSED | QZIP_VERIFY_DECODED, &options, &report, &error);
    if (status != QZIP_OK) {
        goto failure;
    }

    status = qzip_decompress_file(argv[2], argv[3], &options, &error);
    if (status != QZIP_OK) {
        goto failure;
    }

    printf("Verified %" PRIu64 " records in %" PRIu64 " blocks; restored %s\n", report.records_checked,
        report.blocks_checked, argv[3]);
    return 0;

failure:
    fprintf(stderr, "%s: %s\n", qzip_status_string(status), error.message);
    return 1;
}
