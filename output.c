/*************************************************************************
    > File Name: output.c
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#include "output.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#endif


/*! @brief Create the staging file exclusively, keeping its descriptor until close.
 *  @details The Windows CRT lacks mkstemps. A random name alone is insufficient
 *           for exclusivity, so retry only on an actual _O_EXCL collision.
 */
static int output_temporary(char *path, size_t offset)
{
#ifdef _WIN32
    for (int attempt = 0; attempt < 64; ++attempt) {
        unsigned int value;
        if (rand_s(&value)) {
            errno = EIO;
            return -1;
        }
        snprintf(path + offset, PATH_MAX - offset, ".qchunk.%08x.part", value);
        int fd = _open(path, _O_BINARY | _O_WRONLY | _O_CREAT | _O_EXCL | _O_NOINHERIT,
                       _S_IREAD | _S_IWRITE);
        if (fd >= 0 || errno != EEXIST)
            return fd;
    }
    return -1;
#else
    strcpy(path + offset, ".qchunk.XXXXXX.part");
    return mkstemps(path, 5);
#endif
}


int output_open(output_t *out, const char *path, qzip_error_t *error)
{
    size_t len = (size_t)(chunk_basename(path) - path);
    int fd;

    if (chunk_check_new(path, error))
        return -1;

    if (len + sizeof(".qchunk.XXXXXXXX.part") > sizeof(out->temp))
        return chunk_error(error, "temporary path too long for %s", path);

    out->path = path;
    memcpy(out->temp, path, len);
    fd = output_temporary(out->temp, len);
    if (fd < 0) {
        out->temp[0] = '\0';  /* no ownership on failed creation */
        return chunk_error(error, "cannot create temporary file for %s: %s", path, strerror(errno));
    }

    out->fp = fdopen(fd, "wb");
    if (!out->fp) {
        int saved = errno;
        close(fd);
        return chunk_error(error, "fdopen: %s", strerror(saved));
    }
    return 0;
}


/*! @brief Hash the actual bytes accepted by the transport, including the member
 * header and END. A sender may move the file as soon as it becomes visible.
 */
static qzip_status_t output_write(void *user_data, const void *data, size_t size, size_t *written)
{
    output_t *out = user_data;

    *written = fwrite(data, 1, size, out->fp);
    if (*written != size || ferror(out->fp))
        return QZIP_EIO;

    if (out->sha256)
        sha256_update(&out->digest, data, size);

    return QZIP_OK;
}


int output_begin(output_t *out, const qzip_option_t *options, const char *member,
                 char *sha256, qzip_error_t *error)
{
    qzip_io_t io;

    out->sha256 = sha256;
    if (sha256)
        sha256_init(&out->digest);

    /* The SDK borrows the transport. The same owner checks fclose for QZ
     * and manifest files, even when the SDK has already released its handle. */
    qzip_io_init(&io, sizeof(io));
    io.user_data = out;
    io.write = output_write;

    if (qzip_qzip_open_io(&io, "wb", options, &out->writer, error) != QZIP_OK)
        return -1;

    return qzip_begin_member(out->writer, member, error) == QZIP_OK ? 0 : -1;
}


/*! @brief Store the complete file digest in the manifest entry as lowercase hex. */
static void output_digest(output_t *out)
{
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[32];

    sha256_sum(&out->digest, bytes);
    for (size_t i = 0; i < sizeof(bytes); ++i) {
        out->sha256[2*i] = hex[bytes[i] >> 4];
        out->sha256[2*i+1] = hex[bytes[i] & 15];
    }
    out->sha256[64] = '\0';
}


/*! @brief The initial existence check only improves diagnostics. Publication itself
 * must be exclusive, even if another process creates the name during close.
 */
static int output_rename(const char *temp, const char *path)
{
#ifdef _WIN32
    /* Omit MOVEFILE_REPLACE_EXISTING and MOVEFILE_COPY_ALLOWED. */
    if (MoveFileExA(temp, path, 0))
        return 0;
    DWORD code = GetLastError();
    errno = (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS) ? EEXIST :
            (code == ERROR_ACCESS_DENIED ? EACCES : EIO);
    return -1;
#elif defined(__APPLE__)
    return renamex_np(temp, path, RENAME_EXCL);
#elif defined(__linux__) && defined(RENAME_NOREPLACE)
    return renameat2(AT_FDCWD, temp, AT_FDCWD, path, RENAME_NOREPLACE);
#else
    /* link() atomically installs a new name on the same file system. */
    if (link(temp, path))
        return -1;
    if (unlink(temp))
        fprintf(stderr, "[Warning:%s] cannot unlink %s: %s\n", __func__, temp, strerror(errno));
    return 0;
#endif
}


int output_publish(output_t *out, qzip_error_t *error)
{
    if (out->writer) {
        qzip_status_t status = qzip_close(out->writer, error);
        out->writer = NULL;  /* consumed even if writing END failed */
        if (status != QZIP_OK) return -1;
    }
    if (out->sha256)
        output_digest(out);

    if (ferror(out->fp) || fflush(out->fp))
        return chunk_error(error, "cannot flush %s: %s", out->path, strerror(errno));

    int status = fclose(out->fp);
    out->fp = NULL;
    if (status)
        return chunk_error(error, "cannot close %s: %s", out->path, strerror(errno));

    if (chunk_cancelled)
        return -1;

    if (output_rename(out->temp, out->path))
        return chunk_error(error, "cannot publish %s: %s", out->path, strerror(errno));

    out->temp[0] = '\0';
    return 0;
}


void output_destroy(output_t *out)
{
    qzip_abort(out->writer);
    if (out->fp)
        fclose(out->fp);

    if (*out->temp && unlink(out->temp))
        fprintf(stderr, "[Warning:%s] cannot unlink %s: %s\n", __func__, out->temp, strerror(errno));
}
