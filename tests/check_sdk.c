/* Decode through the public single-member SDK API, independently of qchunk.
 * Increase the limits for the 128 and 256 MiB boundary tests. */
#include <qzip.h>

int main(int argc, char **argv)
{
    qzip_option_t options;
    qzip_error_t error;

    if (argc != 3)
        return 2;
    qzip_error_init(&error, sizeof(error));
    if (qzip_option_init(&options, sizeof(options)) != QZIP_OK) {
        fprintf(stderr, "Cannot initialize Qziplib options\n");
        return 1;
    }
    options.max_block_bytes = INT32_MAX - 1;
    options.memory_limit_bytes = UINT64_C(4) << 30;
    if (qzip_decompress_file(argv[1], argv[2], &options, &error) != QZIP_OK) {
        fprintf(stderr, "%s: %s\n", argv[1], error.message);
        return 1;
    }
    return 0;
}
