/*************************************************************************
    > File Name: manifest.c
    > Project: QzipChunk
    > Author: xlzh
    > Mail: xiaolongzhang2015@163.com
 ************************************************************************/

#include "manifest.h"

#include <stdlib.h>


chunk_info_t *manifest_append(manifest_t *manifest, const qzip_cache_t *cache, qzip_error_t *error)
{
    uint64_t records = qzip_cache_count(cache);
    chunk_info_t *entry;

    /* Reserve one more sequence number for the terminal archive. */
    if (!records || manifest->count == UINT64_MAX - 1 || manifest->records > UINT64_MAX - records) {
        chunk_error(error, "invalid FASTQ batch or manifest counter overflow");
        return NULL;
    }
    entry = calloc(1, sizeof(*entry));
    if (!entry) {
        chunk_error(error, "cannot allocate manifest entry");
        return NULL;
    }
    entry->number = ++manifest->count;
    entry->records = records;
    entry->bytes = qzip_cache_bytes(cache);
    manifest->records += records;
    if (manifest->tail)
        manifest->tail->next = entry;
    else
        manifest->head = entry;
    manifest->tail = entry;
    return entry;
}


/*! @brief Basenames are UTF-8. Escape JSON delimiters and every ASCII control
 * character, including tabs and newlines that are legal in POSIX paths.
 */
static void manifest_string(FILE *fp, const char *value)
{
    fputc('"', fp);
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) {
        if (*p < 32)
            fprintf(fp, "\\u%04x", (unsigned)*p);
        else {
            if (*p == '"' || *p == '\\')
                fputc('\\', fp);
            fputc(*p, fp);
        }
    }
    fputc('"', fp);
}


int manifest_publish(const manifest_t *manifest, qzip_error_t *error)
{
    output_t out = {0};
    char name[CHUNK_NAME_SIZE];
    int result = -1;

    if (output_open(&out, manifest->path, error))
        goto cleanup;
    fprintf(out.fp, "{\n  \"version\": 1,\n  \"original_file\": ");
    manifest_string(out.fp, manifest->member);
    fprintf(out.fp, ",\n  \"block_count\": %" PRIu64 ",\n  \"record_count\": %" PRIu64 ",\n  \"blocks\": [",
            manifest->count, manifest->records);

    for (const chunk_info_t *entry = manifest->head; entry; entry = entry->next) {
        if (chunk_cancelled)
            goto cleanup;
        chunk_name(name, manifest->prefix, entry->number);
        /* The sender may already have moved an earlier file. Never stat it. */
        if (!entry->published) {
            chunk_error(error, "unpublished chunk: %s", name);
            goto cleanup;
        }
        fprintf(out.fp, "%s\n    {\"number\": %" PRIu64 ", \"filename\": ",
                entry == manifest->head ? "" : ",", entry->number);
        manifest_string(out.fp, name);
        fprintf(out.fp, ", \"records\": %" PRIu64 ", \"fastq_bytes\": %" PRIu64 ", \"sha256\": \"%s\"}",
                entry->records, entry->bytes, entry->sha256);
    }
    fprintf(out.fp, "\n  ]\n}\n");
    result = output_publish(&out, error);  /* includes ferror, flush and close */

cleanup:
    output_destroy(&out);
    return result;
}


void manifest_destroy(manifest_t *manifest)
{
    while (manifest->head) {
        chunk_info_t *entry = manifest->head;
        manifest->head = entry->next;
        free(entry);
    }
}
