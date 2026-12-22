/*************************************************************************
    > File Name: qchunk.c
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#include "chunk.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif


volatile sig_atomic_t chunk_cancelled = 0;


/*! @brief A handler may interrupt any worker. Leave SDK calls, condition variables
 * and removal of temporary files to the threads that own those resources.
 */
static void chunk_interrupt(int signo)
{
    chunk_cancelled = signo;
}


/*! @brief Run one transfer and report any error after all resources have been released. */
int main(int argc, char **argv)
{
    args_t args = params_parse(argc, argv);
    qzip_error_t error;
    int status;

#ifdef _WIN32
    /* CTRL_BREAK_EVENT is the cancellable event for a console process group. */
    if (signal(SIGINT, chunk_interrupt) == SIG_ERR || signal(SIGBREAK, chunk_interrupt) == SIG_ERR ||
        signal(SIGTERM, chunk_interrupt) == SIG_ERR) {
#else
    struct sigaction action = {0};
    action.sa_handler = chunk_interrupt;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) || sigaction(SIGTERM, &action, NULL)) {
#endif
        fprintf(stderr, "[Error:%s] cannot set signal handler: %s\n", __func__, strerror(errno));
        return EXIT_FAILURE;
    }

    qzip_error_init(&error, sizeof(error));
#ifdef _WIN32
    int created = _mkdir(args.dir);
#else
    int created = mkdir(args.dir, 0777);
#endif

    if (created && errno != EEXIST)
        status = chunk_error(&error, "%s: %s", args.dir, strerror(errno));
    else if (args.mode == PARAMS_ENCODE)
        status = chunk_encode(&args, &error);
    else
        status = chunk_merge(&args, &error);

    if (status) {
        fprintf(stderr, "[Error:%s] %s\n", args.mode == PARAMS_ENCODE ? "encode" : "merge",
                chunk_cancelled ? "cancelled" : error.message);
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
