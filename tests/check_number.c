/* The sixth digit must extend the numeric suffix without changing the prefix. */
#include "chunk.h"

#include <string.h>

volatile sig_atomic_t chunk_cancelled = 0;

int main(void)
{
    char name[CHUNK_NAME_SIZE];

    chunk_name(name, "run-1", 99999);
    if (strcmp(name, "run-1-99999.qz"))
        return 1;
    chunk_name(name, "run-1", 100000);
    if (strcmp(name, "run-1-100000.qz"))
        return 1;
    chunk_name(name, "run-1", UINT64_MAX);
    return strcmp(name, "run-1-18446744073709551615.qz") != 0;
}
