/*************************************************************************
    > File Name: params.c
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#include "params.h"
#include "threadpool.h"
#include "version.h"

#include <getopt.h>
#include <stdlib.h>
#include <string.h>


/*! @brief Print the selected command help, or the command list for mode zero. */
static void params_show_usage(int mode)
{
    fprintf(stderr, "Program: QzipChunk (v%s)\nQziplib: v%s\n", QCHUNK_VERSION_STRING, qzip_version());
    switch (mode) {
    case PARAMS_ENCODE:
        fprintf(stderr,
            "\nUsage: qchunk encode [options]\n\n"
            "[Required]\n"
            "    -i|--input   FILE    one plain or gzip-compressed FASTQ file\n"
            "    -d|--dir     DIR     directory for numbered QZ files and manifest.json\n\n"
            "[Optional]\n"
            "    -c|--codec   STR     sequence codec, bit2 or bwt [bwt]\n"
            "    -t|--thread  INT     compression workers, 1..%d, plus one reader [1]\n"
            "    -b|--block   INT     decoded FASTQ size in MB (1 MiB), multiple of %d [%d]\n"
            "    -h|--help            show this help\n\n"
            "Examples: qchunk encode -i sample.fastq -d ./send -t 8\n"
            "          qchunk encode -i sample.fastq.gz -d ./send-gz -c bit2 -t 8 -b 32\n\n",
            MAX_THREADS, BLOCK_STEP_MB, DEFAULT_BLOCK_MB);
        break;

    case PARAMS_MERGE:
        fprintf(stderr,
            "\nUsage: qchunk merge [options]\n\n"
            "[Required]\n"
            "    -d|--dir     DIR     receive directory, initially empty or partially filled\n"
            "    -o|--output  FILE    new single-member QZ archive (no overwrite)\n\n"
            "[Optional]\n"
            "    -h|--help            show this help\n\n"
            "Detect bit2 or bwt from the first chunk. All chunks must use the same codec.\n"
            "Wait for each missing file until it arrives or the command is cancelled.\n"
            "Example: qchunk merge -d ./recv -o sample.qz\n\n");
        break;

    default:
        fprintf(stderr,
            "\nUsage: qchunk <command> [options]\n\n"
            "Commands:\n"
            "    encode         compress plain or gzip-compressed FASTQ into independent QZ files\n"
            "    merge          assemble numbered QZ files in input order\n\n"
            "Use qchunk <command> --help for options and examples.\n\n");
    }
}


/*! @brief Parse decimal digits only. Check the bound before multiplying, including
 * for values beyond UINT64_MAX, signs, whitespace and attached units.
 */
static int params_number(const char *str, uint64_t limit, uint64_t *value)
{
    uint64_t n = 0;

    for (; *str; ++str) {
        if (*str < '0' || *str > '9')
            return -1;
        unsigned digit = (unsigned)(*str - '0');
        if (n > limit / 10 || (n == limit / 10 && digit > limit % 10))
            return -1;
        n = n * 10 + digit;
    }
    if (!n)
        return -1;

    *value = n;
    return 0;
}


static args_t params_init(int mode)
{
    args_t args = {.mode = mode, .n_thread = 1};
    uint32_t abi = qzip_abi_version();

    if (abi != QZIPLIB_ABI_VERSION) {
        fprintf(stderr, "[Error:%s] Qziplib ABI mismatch (headers %u, library %u)\n",
                __func__, QZIPLIB_ABI_VERSION, (unsigned)abi);
        exit(EXIT_FAILURE);
    }
    if (qzip_option_init(&args.options, sizeof(args.options)) != QZIP_OK) {
        fprintf(stderr, "[Error:%s] cannot initialize Qziplib options\n", __func__);
        exit(EXIT_FAILURE);
    }

    /* Keep the same headroom for expanded payloads on both sides of the wire. */
    args.options.codec = QZIP_CODEC_BWT;
    args.options.max_block_bytes = INT32_MAX - 1;
    args.options.target_block_bytes = DEFAULT_BLOCK_MB * MB_SIZE;
    return args;
}


/*! @brief All options except help require a nonempty argument. */
static void params_check_option(int mode, int opt, char **argv)
{
    if (opt == 'h') {
        params_show_usage(mode);
        exit(EXIT_SUCCESS);
    }
    if (opt == '?' || !optarg || !*optarg) {
        fprintf(stderr, "[Error:%s] invalid or incomplete option '%s'\n", __func__, argv[optind - 1]);
        exit(EXIT_FAILURE);
    }
}


static const struct option encode_options[] = {
    {"input",  required_argument, NULL, 'i'},
    {"dir",    required_argument, NULL, 'd'},
    {"codec",  required_argument, NULL, 'c'},
    {"thread", required_argument, NULL, 't'},
    {"block",  required_argument, NULL, 'b'},
    {"help",   no_argument,       NULL, 'h'},
    {NULL,     0,                 NULL,  0 }
};


static args_t params_encode_parse(int argc, char **argv)
{
    args_t args = params_init(PARAMS_ENCODE);
    uint64_t max_mb = (args.options.max_block_bytes - args.options.max_record_bytes) / MB_SIZE;
    uint64_t threads, block_mb;
    int c;

    max_mb -= max_mb % BLOCK_STEP_MB;

    while ((c = getopt_long(argc, argv, "i:d:c:t:b:h", encode_options, NULL)) != -1) {
        params_check_option(args.mode, c, argv);
        switch (c) {
        case 'i':
            if (args.input) {
                fprintf(stderr, "[Error:%s] encode accepts exactly one input file\n", __func__);
                exit(EXIT_FAILURE);
            }
            args.input = optarg;
            break;
        case 'd':
            args.dir = optarg;
            break;
        case 'c':
            if (strcmp(optarg, "bit2") && strcmp(optarg, "bwt")) {
                fprintf(stderr, "[Error:%s] --codec must be 'bit2' or 'bwt'\n", __func__);
                exit(EXIT_FAILURE);
            }
            args.options.codec = !strcmp(optarg, "bit2") ? QZIP_CODEC_BIT2 : QZIP_CODEC_BWT;
            break;
        case 't':
            if (params_number(optarg, MAX_THREADS, &threads)) {
                fprintf(stderr, "[Error:%s] --thread must be an integer in 1..%d\n", __func__, MAX_THREADS);
                exit(EXIT_FAILURE);
            }
            args.n_thread = (int)threads;
            break;
        case 'b':
            if (params_number(optarg, max_mb, &block_mb) || block_mb % BLOCK_STEP_MB) {
                fprintf(stderr, "[Error:%s] --block must be a positive multiple of %d MB "
                        "(1 MB = 1 MiB, SDK maximum %u MB including room for the last record)\n",
                        __func__, BLOCK_STEP_MB, (unsigned)max_mb);
                exit(EXIT_FAILURE);
            }
            args.options.target_block_bytes = block_mb * MB_SIZE;
            break;
        }
    }
    if (optind != argc || !args.input || !args.dir) {
        fprintf(stderr, "[Error:%s] missing required options or unexpected arguments\n", __func__);
        params_show_usage(args.mode);
        exit(EXIT_FAILURE);
    }

    /* Allow the encoder workspace to grow with large batches. BWT sub-block
     * size and the strict FASTQ policy remain at their SDK defaults. */
    args.options.memory_limit_bytes += 4 * args.options.target_block_bytes;
    return args;
}


static const struct option merge_options[] = {
    {"dir",    required_argument, NULL, 'd'},
    {"output", required_argument, NULL, 'o'},
    {"help",   no_argument,       NULL, 'h'},
    {NULL,     0,                 NULL,  0 }
};


static args_t params_merge_parse(int argc, char **argv)
{
    args_t args = params_init(PARAMS_MERGE);
    int c;

    while ((c = getopt_long(argc, argv, "d:o:h", merge_options, NULL)) != -1) {
        params_check_option(args.mode, c, argv);
        switch (c) {
        case 'd':
            args.dir = optarg;
            break;
        case 'o':
            args.output = optarg;
            break;
        }
    }
    if (optind != argc || !args.dir || !args.output) {
        fprintf(stderr, "[Error:%s] missing required options or unexpected arguments\n", __func__);
        params_show_usage(args.mode);
        exit(EXIT_FAILURE);
    }
    return args;
}


args_t params_parse(int argc, char **argv)
{
    if (argc < 2 || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) {
        params_show_usage(0);
        exit(argc < 2 ? EXIT_FAILURE : EXIT_SUCCESS);
    }

    opterr = 0;
    if (!strcmp(argv[1], "encode"))
        return params_encode_parse(argc - 1, argv + 1);

    if (!strcmp(argv[1], "merge"))
        return params_merge_parse(argc - 1, argv + 1);

    fprintf(stderr, "[Error:%s] unknown command '%s'\n", __func__, argv[1]);
    params_show_usage(0);
    exit(EXIT_FAILURE);
}
