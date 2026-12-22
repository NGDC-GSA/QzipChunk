/* Test-only substitutes for selected public calls. Keep the real codec,
 * filesystem, queue, and producer/worker synchronization under test. */
#include "output.h"
#include "threadpool.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>


/* Only fail the close of a writer, not the initial gzip header probe. */
static __thread FILE *closing_writer;


static int inject(const char *fault)
{
    const char *value = getenv("QCHUNK_TEST");
    return value && !strcmp(value, fault);
}


/* Short, complete records can exercise scheduling without allocating
 * hundreds of MiB each time. Real CLI boundaries are tested separately. */
qzip_status_t test_fastq_open(const char *path, const char *mode, const qzip_option_t *options,
                              qzip_fastq_t **out, qzip_error_t *error)
{
    qzip_option_t small = *options;
    small.target_block_bytes = 256;
    return qzip_fastq_open(path, mode, &small, out, error);
}


qzip_status_t test_fastq_close(qzip_fastq_t *input, qzip_error_t *error)
{
    qzip_status_t status = qzip_fastq_close(input, error);
    if (inject("input-close")) {
        strcpy(error->message, "input close failed");
        return QZIP_EIO;
    }
    return status;
}


int test_add(threadpool_t *pool, void (*function)(void *), void *argument, int flags)
{
    static int attempts = 0; /* only the reader calls threadpool_add */

    if (inject("queue-full") || (inject("retry") && !attempts++)) {
        fprintf(stderr, "queue full\n");
        return threadpool_queue_full;
    }
    return threadpool_add(pool, function, argument, flags);
}


static qzip_status_t test_write(void *data, const void *buffer, size_t size, size_t *written)
{
    (void)data;
    (void)buffer;
    (void)size;
    *written = 0;
    errno = ENOSPC;
    return QZIP_EIO;
}


qzip_status_t test_open_io(const qzip_io_t *io, const char *mode, const qzip_option_t *options,
                           qzip_file_t **out, qzip_error_t *error)
{
    qzip_io_t copy = *io;
    output_t *file = io->user_data;

    if (inject("close"))
        closing_writer = file->fp;
    if (inject("write"))
        copy.write = test_write;
    if (inject("delay") && strstr(file->path, "-00002.qz")) {
        const struct timespec delay = {0, 10000000};
        fprintf(stderr, "delaying second chunk\n");
        while (!chunk_cancelled && access("release", F_OK))
            nanosleep(&delay, NULL);
    }
    return qzip_qzip_open_io(&copy, mode, options, out, error);
}


qzip_status_t test_close(qzip_file_t *file, qzip_error_t *error)
{
    qzip_status_t status = qzip_close(file, error);
    if (inject("end")) {
        strcpy(error->message, "END close failed");
        return QZIP_EIO;
    }
    return status;
}


int test_fclose(FILE *fp)
{
    int writing = fp == closing_writer;
    closing_writer = NULL;
    int status = fclose(fp);
    if (inject("close") && writing) {
        errno = EIO;
        return EOF;
    }
    return status;
}
