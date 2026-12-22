/* Decode FASTQ bytes from a QZ archive and recompress them into one output member. */
#include <stdio.h>
#include <qzip.h>

int main(int argc, char **argv)
{
    unsigned char buffer[16384];
    qzip_file_t *input = NULL;
    qzip_file_t *output = NULL;
    qzip_option_t options;
    qzip_error_t error;
    qzip_status_t status;

    if (argc != 3) {
        fprintf(stderr, "Usage: %s input.qz output.qz\n", argv[0]);
        return 2;
    }

    qzip_error_init(&error, sizeof(error));
    status = qzip_option_init(&options, sizeof(options));
    if (status != QZIP_OK) {
        goto cleanup;
    }
    options.codec = QZIP_CODEC_BIT2;

    status = qzip_qzip_open(argv[1], "rb", &options, &input, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    status = qzip_qzip_open(argv[2], "wb", &options, &output, &error);
    if (status != QZIP_OK) {
        goto cleanup;
    }

    for (;;) {
        size_t bytes_read = 0;
        qzip_status_t read_status = qzip_read(input, buffer, sizeof(buffer), &bytes_read, &error);
        if (read_status != QZIP_OK && read_status != QZIP_EOF) {
            status = read_status;
            goto cleanup;
        }

        if (bytes_read != 0) {
            size_t bytes_written = 0;
            status = qzip_write(output, buffer, bytes_read, &bytes_written, &error);
            if (status != QZIP_OK) {
                goto cleanup;
            }
            if (bytes_written != bytes_read) {
                status = QZIP_EIO;
                snprintf(error.message, sizeof(error.message), "Incomplete SDK byte write");
                goto cleanup;
            }
        }

        if (read_status == QZIP_EOF) {
            /* Concatenate all input members into one output FASTQ stream. */
            status = qzip_next_member(input, &error);
            if (status == QZIP_EOF) {
                break;
            }
            if (status != QZIP_OK) {
                goto cleanup;
            }
        }
    }

    /* Close consumes the handle, including when it returns an error. */
    status = qzip_close(input, &error);
    input = NULL;
    if (status != QZIP_OK) {
        goto cleanup;
    }

    /* Writer close finalizes buffered records and member headers. */
    status = qzip_close(output, &error);
    output = NULL;

cleanup:
    if (status != QZIP_OK) {
        fprintf(stderr, "%s: %s\n", qzip_status_string(status), error.message);
    }

    /* Abort releases partial handles without completing an unfinished write. */
    qzip_abort(output);
    qzip_abort(input);
    return status == QZIP_OK ? 0 : 1;
}
