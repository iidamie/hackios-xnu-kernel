/* SPDX-License-Identifier: MIT */
#ifndef ACE6_LOG_H
#define ACE6_LOG_H

#include <stdint.h>

#define ACE6_LOG_VERSION 1
#define ACE6_LOG_BYTES 960

/* kern.ace6_log.<version>.<cursor-high>.<cursor-low>, read-only and root-only.
 * A start greater than the requested cursor reports an overwritten interval.
 * total is the byte count before return-time linearisation. */
struct ace6_log_chunk {
    uint64_t start, end, total, monotonic_ns;
    uint32_t version, length;
    uint8_t data[ACE6_LOG_BYTES];
};

/* Called with the existing loader log lock held. No extra log or allocation. */
static inline void
ace6_log_copy(struct ace6_log_chunk *chunk, const char *log, uint64_t total,
    uint64_t cursor, uint32_t head, uint32_t ring)
{
    uint64_t start = cursor;
    uint64_t limit = total;
    if (cursor < head) {
        if (limit > head) limit = head;
    } else {
        uint64_t oldest = total > (uint64_t)head + ring ? total - ring : head;
        if (start < oldest) start = oldest;
    }
    uint64_t count = limit - start;
    if (count > ACE6_LOG_BYTES) count = ACE6_LOG_BYTES;
    if (start < head) {
        __builtin_memcpy(chunk->data, log + start, count);
    } else {
        uint64_t offset = (start - head) % ring;
        uint64_t first = count < ring - offset ? count : ring - offset;
        __builtin_memcpy(chunk->data, log + head + offset, first);
        __builtin_memcpy(chunk->data + first, log + head, count - first);
    }
    chunk->version = ACE6_LOG_VERSION;
    chunk->start = start;
    chunk->end = start + count;
    chunk->total = total;
    chunk->length = (uint32_t)count;
}

#endif
