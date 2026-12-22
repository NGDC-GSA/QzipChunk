/*************************************************************************
    > File Name: encode.c
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#include "chunk.h"
#include "manifest.h"
#include "threadpool.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include <windows.h>
#endif


/* -------------------- FASTQ reader and compression workers -------------------- */

typedef struct encode_t encode_t;

/*! @typedef task_t
  @abstract One bounded cache slot, owned by exactly one reader, queue or worker.
  @field next  Valid only while this slot is on the idle list.
  @field info  Stable manifest entry. The cache can be reused as soon as the task ends.
 */
typedef struct task_t {
    encode_t *encode;
    struct task_t *next;
    qzip_cache_t *cache;
    chunk_info_t *info;
} task_t;


/* A worker reuses the codec workspace and the compressed payload buffer.
 * No codec state, borrowed views or error descriptors cross worker threads. */
typedef struct {
    qzip_ctx_t *ctx;
    qzip_block_t *block;
} worker_t;


/*! @typedef encode_t
  @abstract State shared for one invocation of qchunk encode.
  @field slots  One cache per worker and one for read-ahead.
  @field lock   Protects idle, failed and the first diagnostic, never disk or codec work.
  @field ready  Wake the reader when any worker returns a slot or reports an error.
 */
struct encode_t {
    const args_t *args;
    const char *alias_suffix;  /* Only needed if the SDK would select the wrong transport. */
    manifest_t manifest;
    threadpool_t *pool;
    pthread_key_t worker_key;
    task_t slots[MAX_THREADS + 1];
    task_t *idle;
    pthread_mutex_t lock;
    pthread_cond_t ready;
    int failed;
    qzip_error_t *error;
};


/*! @brief Keep the first failure and wake a reader blocked on its cache pool. */
static void encode_fail(encode_t *encode, const char *where, const char *reason)
{
    pthread_mutex_lock(&encode->lock);
    if (!encode->failed) {
        encode->failed = 1;
        chunk_error(encode->error, "%s: %s", where, reason);
    }
    pthread_cond_broadcast(&encode->ready);
    pthread_mutex_unlock(&encode->lock);
}


/*! @brief Check both worker failure and user cancellation outside the queue lock. */
static int encode_stopped(encode_t *encode)
{
    pthread_mutex_lock(&encode->lock);
    int stopped = encode->failed || chunk_cancelled;
    pthread_mutex_unlock(&encode->lock);
    return stopped;
}


/*! @brief Called with lock held. A signal handler cannot signal a condition
 * variable, so bound each wait even when every worker is busy.
 */
static void encode_wait(encode_t *encode)
{
    struct timespec until;

    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += 200000000;
    if (until.tv_nsec >= 1000000000) {
        until.tv_sec++;
        until.tv_nsec -= 1000000000;
    }
    int status = pthread_cond_timedwait(&encode->ready, &encode->lock, &until);
    if (status && status != ETIMEDOUT && !encode->failed) {
        encode->failed = 1;
        chunk_error(encode->error, "cache wait: %s", strerror(status));
    }
}


/*! @brief Take any idle cache, or return NULL when the transfer must stop. */
static task_t *encode_acquire(encode_t *encode)
{
    task_t *task = NULL;

    pthread_mutex_lock(&encode->lock);
    while (!encode->idle && !encode->failed && !chunk_cancelled)
        encode_wait(encode);

    if (!encode->failed && !chunk_cancelled) {
        task = encode->idle;
        encode->idle = task->next;
    }
    pthread_mutex_unlock(&encode->lock);
    return task;
}


/*! @brief Return a consumed slot and wake the single reader, regardless of sequence number. */
static void encode_release(task_t *task)
{
    encode_t *encode = task->encode;

    /* Compression consumes the cache even when it fails. */
    qzip_cache_clear(task->cache);
    task->info = NULL;
    pthread_mutex_lock(&encode->lock);
    task->next = encode->idle;
    encode->idle = task;
    pthread_cond_signal(&encode->ready);
    pthread_mutex_unlock(&encode->lock);
}


/*! @brief Release a partially initialized worker or the TLS value of a terminating thread. */
static void worker_destroy(void *data)
{
    worker_t *worker = data;
    qzip_block_destroy(worker->block);
    qzip_ctx_destroy(worker->ctx);
    free(worker);
}


/*! @brief Allocate a private codec and output block on first use by this pool thread. */
static worker_t *worker_get(encode_t *encode, qzip_error_t *error)
{
    worker_t *worker = pthread_getspecific(encode->worker_key);

    if (worker)
        return worker;

    worker = calloc(1, sizeof(*worker));
    if (!worker) {
        chunk_error(error, "cannot allocate worker");
        return NULL;
    }
    if (qzip_ctx_create(&encode->args->options, &worker->ctx, error) != QZIP_OK ||
        qzip_block_create(&worker->block, error) != QZIP_OK)
        goto fail;

    int status = pthread_setspecific(encode->worker_key, worker);
    if (status) {
        chunk_error(error, "cannot attach worker: %s", strerror(status));
        goto fail;
    }
    return worker;

fail:
    worker_destroy(worker);
    return NULL;
}


/*! @brief The terminal file follows exactly the same writer path, with block and
 * sha256 both NULL. Only the coordinator may request it, after all joins.
 */
static int encode_publish(encode_t *encode, const char *name, const qzip_block_t *block,
                          char *sha256, qzip_error_t *error)
{
    output_t out = {0};
    char path[PATH_MAX];
    int result = -1;

    if (chunk_path(path, encode->args->dir, name, error) ||
        output_open(&out, path, error) ||
        output_begin(&out, &encode->args->options, encode->manifest.member, sha256, error))
        goto cleanup;

    if (block && qzip_write_block(out.writer, block, error) != QZIP_OK)
        goto cleanup;

    if (!encode_stopped(encode))
        result = output_publish(&out, error);

cleanup:
    output_destroy(&out);
    return result;
}


/*! @brief Compress, close and publish a single DATA file before returning the cache. */
static void encode_process(void *data)
{
    task_t *task = data;
    encode_t *encode = task->encode;
    chunk_info_t *info = task->info;
    worker_t *worker;
    qzip_error_t error;
    char name[CHUNK_NAME_SIZE];

    if (encode_stopped(encode))
        goto cleanup;

    chunk_name(name, encode->manifest.prefix, info->number);
    qzip_error_init(&error, sizeof(error));
    worker = worker_get(encode, &error);

    /* A failed compress leaves the OLD block intact. Never reach the writer
     * unless this call has replaced it with the current cache's DATA. */
    if (!worker || qzip_block_compress(worker->ctx, task->cache, worker->block, &error) != QZIP_OK) {
        encode_fail(encode, name, error.message);
        goto cleanup;
    }
    if (encode_stopped(encode))
        goto cleanup;

    if (encode_publish(encode, name, worker->block, info->sha256, &error)) {
        encode_fail(encode, name, error.message);
        goto cleanup;
    }
    info->published = 1;
    fprintf(stderr, "[encode] published %s (%" PRIu64 " records, %" PRIu64 " bytes)\n",
            name, info->records, info->bytes);

cleanup:
    encode_release(task);
}


/*! @brief Every pending task owns a slot. The queue normally holds all slots, but
 * retain ownership and sleep on backpressure if a smaller queue is used.
 */
static int encode_submit(encode_t *encode, task_t *task)
{
    int status = threadpool_queue_full;

    pthread_mutex_lock(&encode->lock);
    while (!encode->failed && !chunk_cancelled) {
        status = threadpool_add(encode->pool, encode_process, task, 0);
        if (status != threadpool_queue_full)
            break;

        encode_wait(encode);
    }
    pthread_mutex_unlock(&encode->lock);
    if (status && status != threadpool_queue_full)
        encode_fail(encode, "threadpool_add", "cannot submit FASTQ batch");

    return status;
}


/*!
 * @brief Open by content even when the filename would select a different SDK transport.
 * @note The SDK selects gzip by the literal .gz suffix. A temporary link supplies
 *     that suffix without copying the input or changing the stored member name.
 *     On Windows the handle must close before the link can be removed.
 */
static int encode_open_input(const encode_t *encode, qzip_fastq_t **input, char alias[PATH_MAX],
                             qzip_error_t *error)
{
    const args_t *args = encode->args;
    const char *suffix = encode->alias_suffix;
    if (!suffix)
        return qzip_fastq_open(args->input, "rb", &args->options, input, error);

#ifdef _WIN32
    unsigned int nonce;
    char name[48], candidate[PATH_MAX];
    if (rand_s(&nonce))
        return chunk_error(error, "cannot generate input link name");
    snprintf(name, sizeof(name), ".qchunk.%08x.input%s", nonce, suffix);
    if (chunk_path(candidate, args->dir, name, error))
        return -1;
    if (!CreateHardLinkA(candidate, args->input, NULL)) {
        DWORD code = GetLastError();
        if (code != ERROR_NOT_SAME_DEVICE)
            return chunk_error(error, "cannot link input (Windows error %lu)", (unsigned long)code);
        /* Hard links must be on the input volume. Try its parent for a cross-drive transfer. */
        size_t dir_len = (size_t)(chunk_basename(args->input) - args->input);
        if (dir_len + strlen(name) >= sizeof(candidate))
            return chunk_error(error, "input link path too long");
        memcpy(candidate, args->input, dir_len);
        strcpy(candidate + dir_len, name);
        if (!CreateHardLinkA(candidate, args->input, NULL))
            return chunk_error(error, "cannot link input (Windows error %lu)", (unsigned long)GetLastError());
    }
    strcpy(alias, candidate);  /* Cleanup owns only a successfully created link. */
    return qzip_fastq_open(alias, "rb", &args->options, input, error);
#else
    char directory[PATH_MAX], target[PATH_MAX];
    const char *temp = getenv("TMPDIR");
    if (chunk_path(directory, temp && *temp ? temp : "/tmp", "qchunk.XXXXXX", error))
        return -1;
    if (!realpath(args->input, target) || !mkdtemp(directory))
        return chunk_error(error, "cannot prepare input link: %s", strerror(errno));

    int status = -1;
    if (!chunk_path(alias, directory, suffix, error)) {
        if (symlink(target, alias))
            chunk_error(error, "cannot link input: %s", strerror(errno));
        else {
            status = qzip_fastq_open(alias, "rb", &args->options, input, error);
            if (unlink(alias))
                fprintf(stderr, "[Warning:%s] cannot unlink %s: %s\n", __func__, alias, strerror(errno));
        }
    }
    if (rmdir(directory))
        fprintf(stderr, "[Warning:%s] cannot remove %s: %s\n", __func__, directory, strerror(errno));
    return status;
#endif
}


/*! @brief Own the FASTQ stream from open through close and assign all sequence numbers. */
static void *encode_reader(void *data)
{
    encode_t *encode = data;
    const args_t *args = encode->args;
    qzip_fastq_t *input = NULL;
    qzip_error_t error;
    qzip_status_t status;
    task_t *task;
    char alias[PATH_MAX] = {0};

    qzip_error_init(&error, sizeof(error));
    if (encode_open_input(encode, &input, alias, &error) != QZIP_OK) {
        encode_fail(encode, args->input, error.message);
        goto cleanup;
    }

    /* The SDK tests target_block_bytes AFTER appending a full four-line
     * record. A short final batch returns OK, followed by an empty EOF. */
    while ((task = encode_acquire(encode)) != NULL) {
        status = qzip_fastq_read_cache(input, task->cache, &error);
        if (status != QZIP_OK || encode_stopped(encode)) {
            if (status != QZIP_OK && status != QZIP_EOF)
                encode_fail(encode, args->input, error.message);
            encode_release(task);  /* discard any partial batch on a read failure */
            break;
        }
        task->info = manifest_append(&encode->manifest, task->cache, &error);
        if (!task->info || encode_submit(encode, task)) {
            if (!task->info)
                encode_fail(encode, args->input, error.message);
            encode_release(task);
            break;
        }
        /* On success the queue owns task. It may already have been reused. */
    }
    if (qzip_fastq_close(input, &error) != QZIP_OK)
        encode_fail(encode, args->input, error.message);

cleanup:
#ifdef _WIN32
    if (*alias && unlink(alias))
        encode_fail(encode, alias, strerror(errno));
#endif
    return NULL;
}


/*! @brief Identify gzip before choosing the SDK path transport. gzread can
 * silently pass through plain bytes, so a .gz input must have a valid header.
 * Never retry a failed gzip stream as plain FASTQ.
 */
static int encode_check_input(const char *input, const char **alias_suffix, qzip_error_t *error)
{
    struct stat st;
    unsigned char magic[3];

    if (stat(input, &st))
        return chunk_error(error, "%s: %s", input, strerror(errno));

    if (!S_ISREG(st.st_mode))
        return chunk_error(error, "expected a regular FASTQ file: %s", input);

    FILE *fp = fopen(input, "rb");
    if (!fp)
        return chunk_error(error, "%s: %s", input, strerror(errno));

    size_t size = fread(magic, 1, sizeof(magic), fp);
    int failed = ferror(fp);
    if (fclose(fp))
        return chunk_error(error, "cannot close %s: %s", input, strerror(errno));
    if (failed)
        return chunk_error(error, "cannot read %s", input);

    const char *ext = strrchr(input, '.');
    int named_gzip = ext && !strcmp(ext, ".gz");
    int gzip = size == sizeof(magic) && !memcmp(magic, "\x1f\x8b\x08", sizeof(magic));
    if (!gzip && (named_gzip || (size && magic[0] == 0x1f)))
        return chunk_error(error, "invalid gzip header: %s", input);

    if (!gzip && size && magic[0] != '@')
        return chunk_error(error, "expected plain or gzip-compressed FASTQ: %s", input);

    *alias_suffix = NULL;
    if (gzip && !named_gzip)
        *alias_suffix = ".gz";
    else if (!gzip && ext && !strcmp(ext, ".bz2"))
        *alias_suffix = ".fastq";  /* The SDK also selects bzip2 by suffix. */
    return 0;
}


/*! @brief Start the pipeline, join its threads, then publish the manifest and terminal member. */
static int encode_run(encode_t *encode)
{
    const args_t *args = encode->args;
    manifest_t *manifest = &encode->manifest;
    qzip_error_t *error = encode->error;
    int n_slots = args->n_thread + 1;
    char name[CHUNK_NAME_SIZE];
    pthread_t reader;

    for (int i = 0; i < n_slots; i++) {
        task_t *task = &encode->slots[i];
        if (qzip_cache_create(&args->options, &task->cache, error) != QZIP_OK)
            return -1;
        task->encode = encode;
        task->next = encode->idle;
        encode->idle = task;
    }
    encode->pool = threadpool_create(args->n_thread, n_slots, 0);
    if (!encode->pool)
        return chunk_error(error, "cannot start %d workers", args->n_thread);

    /* Create the encode reader thread for fastq caching. */
    int status = pthread_create(&reader, NULL, encode_reader, encode);
    if (status)
        encode_fail(encode, "pthread_create", strerror(status));
    else if ((status = pthread_join(reader, NULL)))
        encode_fail(encode, "pthread_join", strerror(status));

    /* Even on failure, drain queued tasks so they can release their caches.
     * Graceful shutdown joins active writers and runs their TLS destructors. */
    if (threadpool_destroy(encode->pool, threadpool_graceful))
        encode_fail(encode, "threadpool_destroy", "cannot join workers");

    if (encode_stopped(encode) || manifest_publish(manifest, error))
        return -1;

    chunk_name(name, manifest->prefix, manifest->count + 1);
    if (encode_publish(encode, name, NULL, NULL, error))
        return -1;

    fprintf(stderr, "[encode] published %s (END), %" PRIu64 " DATA blocks, %" PRIu64 " records\n",
            name, manifest->count, manifest->records);
    return 0;
}


int chunk_encode(const args_t *args, qzip_error_t *error)
{
    encode_t encode = {0};
    manifest_t *manifest = &encode.manifest;
    int status, result = -1;

    encode.args = args;
    encode.error = error;
    manifest->member = chunk_basename(args->input);
    if (chunk_prefix(manifest->member, manifest->prefix, error) ||
        encode_check_input(args->input, &encode.alias_suffix, error) ||
        chunk_path(manifest->path, args->dir, MANIFEST_NAME, error) ||
        chunk_check_new(manifest->path, error) ||
        chunk_scan(args->dir, manifest->prefix, 1, error))
        return -1;

    status = pthread_mutex_init(&encode.lock, NULL);
    if (status)
        return chunk_error(error, "pthread_mutex_init: %s", strerror(status));

    status = pthread_cond_init(&encode.ready, NULL);
    if (status) {
        chunk_error(error, "pthread_cond_init: %s", strerror(status));
        goto destroy_lock;
    }
    status = pthread_key_create(&encode.worker_key, worker_destroy);
    if (status) {
        chunk_error(error, "pthread_key_create: %s", strerror(status));
        goto destroy_cond;
    }

    result = encode_run(&encode);
    for (int i = 0; i <= args->n_thread; ++i)
        qzip_cache_destroy(encode.slots[i].cache);

    manifest_destroy(manifest);
    pthread_key_delete(encode.worker_key);

destroy_cond:
    pthread_cond_destroy(&encode.ready);
destroy_lock:
    pthread_mutex_destroy(&encode.lock);
    return result;
}
