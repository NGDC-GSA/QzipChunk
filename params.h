/*************************************************************************
    > File Name: params.h
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#ifndef QCHUNK_PARAMS_H
#define QCHUNK_PARAMS_H

#include <qzip.h>

#define MB_SIZE (UINT64_C(1) << 20)
#define DEFAULT_BLOCK_MB 128
#define BLOCK_STEP_MB 32

/*! @brief Operation selected by the first command line argument. */
enum ParamsMode {
    PARAMS_ENCODE = 1, /**< Compress one plain or gzip FASTQ input into numbered archives. */
    PARAMS_MERGE = 2   /**< Combine numbered archives into a single QZ member. */
};


/*!
 * @brief Caller-owned settings for one encode or merge operation.
 * @note Path pointers borrow argument strings. Keep those strings and this structure
 *     valid and unchanged until the command returns.
 */
typedef struct {
    int mode;              /**< Selected ParamsMode value. */
    int n_thread;          /**< Encode workers, excluding the dedicated FASTQ reader. */
    const char *input;     /**< Source FASTQ path for encode, NULL for merge. */
    const char *output;    /**< Final QZ destination for merge, NULL for encode. */
    const char *dir;       /**< Send directory for encode or receive directory for merge. */
    qzip_option_t options; /**< Initialized SDK options, including batch size and memory limits. */
} args_t;


/*!
 * @brief Parse a command, validate its options and initialize the SDK settings.
 *
 * @param[in] argc Argument count including the program name.
 * @param[in,out] argv Argument vector from main. getopt_long may reorder pointers.
 * @return Validated settings by value. Path pointers borrow strings from argv.
 * @note Exits with EXIT_SUCCESS for requested help or EXIT_FAILURE on error.
 * @note Call once before starting workers. The parser uses the process-wide getopt state.
 */
args_t params_parse(int argc, char **argv);

#endif //QCHUNK_PARAMS_H
