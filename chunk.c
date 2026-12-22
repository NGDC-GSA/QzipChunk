/*************************************************************************
    > File Name: chunk.c
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#include "chunk.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#endif


int chunk_error(qzip_error_t *error, const char *format, ...)
{
    va_list ap;

    va_start(ap, format);
    vsnprintf(error->message, sizeof(error->message), format, ap);
    va_end(ap);
    return -1;
}


const char *chunk_basename(const char *path)
{
    const char *last = strrchr(path, '/');
#ifdef _WIN32
    const char *backslash = strrchr(path, '\\');
    if (backslash && (!last || backslash > last))
        last = backslash;
    if (!last && path[0] && path[1] == ':')
        last = path + 1;  /* C:relative-path */
#endif
    return last ? last + 1 : path;
}


int chunk_prefix(const char *name, char prefix[MEMBER_SIZE], qzip_error_t *error)
{
    size_t len = strlen(name);

    if (len >= MEMBER_SIZE)
        return chunk_error(error, "FASTQ member name exceeds the 127-byte QZ limit");

    if (chunk_basename(name) != name)
        return chunk_error(error, "expected a FASTQ basename: %s", name);

    /* Naming is independent of the input transport. Keep the original
     * basename in every QZ header and strip suffixes only for numbering. */
    if (len >= 3 && !strcmp(name + len - 3, ".gz"))
        len -= 3;

    if (len >= 6 && !strncmp(name + len - 6, ".fastq", 6))
        len -= 6;

    else if (len >= 3 && !strncmp(name + len - 3, ".fq", 3))
        len -= 3;

    if (!len || (len <= 2 && !strncmp(name, "..", len)))
        return chunk_error(error, "invalid FASTQ basename: %s", name);

    memcpy(prefix, name, len);
    prefix[len] = '\0';
    return 0;
}


void chunk_name(char name[CHUNK_NAME_SIZE], const char *prefix, uint64_t number)
{
    snprintf(name, CHUNK_NAME_SIZE, "%s-%05" PRIu64 ".qz", prefix, number);
}


int chunk_path(char path[PATH_MAX], const char *dir, const char *name, qzip_error_t *error)
{
    int n = snprintf(path, PATH_MAX, "%s/%s", dir, name);
    if (n < 0 || n >= PATH_MAX)
        return chunk_error(error, "path too long for %s", name);
    return 0;
}


int chunk_received(const char *path, qzip_error_t *error)
{
#ifdef _WIN32
    /* MinGW has no portable lstat. Reject junctions and symbolic links
     * before opening an input or deciding that a destination is free. */
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
            return 0;
        return chunk_error(error, "%s: Windows error %lu", path, (unsigned long)code);
    }
    if (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))
        return chunk_error(error, "%s is not a regular file", path);
#else
    struct stat st;
    if (lstat(path, &st)) {
        if (errno == ENOENT)
            return 0;
        return chunk_error(error, "%s: %s", path, strerror(errno));
    }
    if (!S_ISREG(st.st_mode))
        return chunk_error(error, "%s is not a regular file", path);
#endif
    return 1;
}


int chunk_check_new(const char *path, qzip_error_t *error)
{
    int status = chunk_received(path, error);
    if (status > 0)
        return chunk_error(error, "refusing to overwrite %s", path);

    return status;
}


/*! @brief Inspect only canonical numbered names. Looking at the last '-' keeps
 * prefixes such as run-01-R1 intact. Never sort directory entries as text.
 */
static int chunk_match(const char *name, char *prefix, int encoding, qzip_error_t *error)
{
    const char *dash = strrchr(name, '-');
    const char *p;
    uint64_t number = 0;

    if (!dash || dash == name)
        return 0;

    for (p = dash + 1; *p >= '0' && *p <= '9'; ++p)
        ;

    if (p - dash < 6 || strcmp(p, ".qz"))
        return 0;

    if (encoding)
        return chunk_error(error, "numbered file already present: %s", name);

    if (dash - name >= MEMBER_SIZE || (p - dash > 6 && dash[1] == '0'))
        return chunk_error(error, "invalid chunk filename: %s", name);

    for (p = dash + 1; *p != '.'; ++p) {
        unsigned digit = (unsigned)(*p - '0');
        if (number > (UINT64_MAX - digit) / 10)
            return chunk_error(error, "chunk number overflow: %s", name);
        number = number * 10 + digit;
    }
    if (!number)
        return chunk_error(error, "chunk numbers start at 00001: %s", name);

    size_t len = (size_t)(dash - name);
    if (!*prefix) {
        memcpy(prefix, name, len);
        prefix[len] = '\0';
    }
    else if (strlen(prefix) != len || memcmp(prefix, name, len)) {
        return chunk_error(error, "conflicting transfer prefixes: %s and %s", prefix, name);
    }
    return 0;
}


int chunk_scan(const char *dir, char prefix[MEMBER_SIZE], int encoding, qzip_error_t *error)
{
    DIR *stream = opendir(dir);
    struct dirent *entry;
    int status = 0;

    if (!stream)
        return chunk_error(error, "%s: %s", dir, strerror(errno));

    for (;;) {
        errno = 0;
        entry = readdir(stream);
        if (!entry) {
            /* MinGW's _findnext sets ENOENT at the end of a search. */
#ifdef _WIN32
            if (errno && errno != ENOENT)
#else
            if (errno)
#endif
                status = chunk_error(error, "cannot read %s: %s", dir, strerror(errno));
            break;
        }
        if (chunk_cancelled || chunk_match(entry->d_name, prefix, encoding, error)) {
            status = -1;
            break;
        }
    }
    if (closedir(stream) && !status)
        status = chunk_error(error, "cannot close %s: %s", dir, strerror(errno));
    return status;
}
