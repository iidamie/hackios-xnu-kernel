/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../xnu26/files/bsd/sys/ace6_log.h"

int main(void)
{
    enum { HEAD = 17, RING = 2101 };
    char log[HEAD + RING];
    for (uint64_t total = 0; total < 9000; total += 31) {
        for (uint64_t i = 0; i < total; ++i)
            log[i < HEAD ? i : HEAD + (i - HEAD) % RING] = (char)(i % 251);
        uint64_t cursor = 0, copied = 0, gaps = 0;
        do {
            struct ace6_log_chunk chunk = {0};
            ace6_log_copy(&chunk, log, total, cursor, HEAD, RING);
            assert(chunk.version == ACE6_LOG_VERSION && chunk.total == total);
            assert(chunk.start >= cursor && chunk.end <= total);
            assert(chunk.length == chunk.end - chunk.start && chunk.length <= ACE6_LOG_BYTES);
            gaps += chunk.start - cursor;
            for (unsigned i = 0; i < chunk.length; ++i)
                assert(chunk.data[i] == (chunk.start + i) % 251);
            copied += chunk.length;
            cursor = chunk.end;
        } while (cursor < total);
        assert(copied + gaps == total);
        assert(gaps == (total > HEAD + RING ? total - HEAD - RING : 0));
    }
    puts("Loader log cursor, preserved head, ring wrap and explicit gaps passed");
}
