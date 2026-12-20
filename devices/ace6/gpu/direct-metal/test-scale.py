#!/usr/bin/env python3
"""Check production bilinear pixels, vector stores and source row boundaries."""
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
FB = HERE.parents[3] / 'xnu26/files/iokit/Kernel'

SOURCE = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <sys/mman.h>
#include <unistd.h>

static uintptr_t watchedBegin, watchedEnd;
static unsigned vectorStores;
static void *checkedCopy(void *dst, const void *src, size_t bytes) {
    uintptr_t at = reinterpret_cast<uintptr_t>(dst);
    if (at >= watchedBegin && at < watchedEnd) {
        assert(bytes == 16 && (at & 15) == 0 && bytes <= watchedEnd - at);
        vectorStores++;
    }
    return std::memcpy(dst, src, bytes);
}
#define __builtin_memcpy checkedCopy
#include "MiniFramebufferScale.h"
#undef __builtin_memcpy

static uint32_t expectedPixel(uint32_t a, uint32_t b, unsigned weight) {
    uint32_t result = 0;
    for (unsigned shift = 0; shift < 32; shift += 8) {
        unsigned channel = (((a >> shift) & 255) * (256 - weight) +
                            ((b >> shift) & 255) * weight) / 256;
        result |= channel << shift;
    }
    return result;
}

static int64_t sample(int64_t index, int64_t width, int64_t output) {
    int64_t at = ((2 * index + 1) * width - output) * 128 / output;
    return std::max<int64_t>(0, std::min(at, (width - 1) * 256));
}

static void checkRows() {
    unsigned cases = 0;
    for (unsigned width : {1u, 2u, 3u, 4u, 7u, 13u, 32u, 63u, 64u, 65u, 127u}) {
        for (unsigned output : {0u, 1u, 2u, 3u, 4u, 7u, 9u, 16u, 31u, 64u, 129u}) {
            for (unsigned first : {0u, 1u, 3u}) {
                unsigned end = std::max(first, output);
                unsigned count = end - first;
                std::vector<uint32_t> columns(count);
                std::vector<uint16_t> weights(count);
                for (unsigned i = 0; i < count; i++) {
                    int64_t at = sample(first + i, width, output);
                    columns[i] = at >> 8;
                    weights[i] = columns[i] + 1 < width ? at & 255 : 0;
                }
                for (unsigned sourceOffset = 0; sourceOffset < 4; sourceOffset++) {
                    for (unsigned targetOffset = 0; targetOffset < 4; targetOffset++) {
                        for (bool uniform : {false, true}) {
                            std::vector<uint32_t> source(sourceOffset + width);
                            auto *from = source.data() + sourceOffset;
                            for (unsigned i = 0; i < width; i++) {
                                from[i] = uniform ? 0x35dca701 : (i * 0x1234567u) ^ 0x3c91ae75u;
                            }
                            std::vector<uint32_t> actual(targetOffset + count + 4, 0xdeadbeefu);
                            auto expected = actual;
                            for (unsigned i = 0; i < count; i++) {
                                uint32_t a = from[columns[i]], b = from[columns[i] + (weights[i] != 0)];
                                expected[targetOffset + i] = expectedPixel(a, b, weights[i]);
                            }
                            auto *out = actual.data() + targetOffset;
                            watchedBegin = reinterpret_cast<uintptr_t>(out);
                            watchedEnd = watchedBegin + count * 4;
                            vectorStores = 0;
                            scaleRow(from, out, columns.data(), weights.data(), count, width);
                            assert(actual == expected);
                            unsigned prefix = std::min(count, unsigned((-watchedBegin & 15) / 4));
                            assert(vectorStores == (count - prefix) / 4);
                            cases++;
                        }
                    }
                }
            }
        }
    }
    watchedBegin = watchedEnd = 0;
    printf("Bilinear alignment, repeated and skipped columns, clipping and all channels: %u cases passed\n", cases);
}

static void checkSourceBoundary() {
    size_t page = sysconf(_SC_PAGESIZE);
    auto *memory = static_cast<uint8_t *>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE,
                                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(memory != MAP_FAILED);
    assert(mprotect(memory + page, page, PROT_NONE) == 0);
    auto *from = reinterpret_cast<uint32_t *>(memory + page) - 5;
    for (unsigned i = 0; i < 5; i++) from[i] = 0x1234567u * (i + 1);
    for (unsigned count : {4u, 5u, 8u, 9u, 40u}) {
        uint32_t columns[40];
        uint16_t weights[40];
        alignas(16) uint32_t result[40];
        for (unsigned i = 0; i < count; i++) {
            int64_t at = sample(i, 5, count);
            columns[i] = at >> 8;
            weights[i] = at & 255;
        }
        scaleRow(from, result, columns, weights, count, 5);
        for (unsigned i = 0; i < count; i++) {
            assert(result[i] == expectedPixel(from[columns[i]], from[columns[i] + (weights[i] != 0)], weights[i]));
        }
    }
    assert(munmap(memory, page * 2) == 0);
    puts("Bilinear vector and scalar source reads stay inside the final pixel");
}

int main() {
    checkRows();
    checkSourceBoundary();
}
'''


def main():
    with tempfile.TemporaryDirectory() as temporary:
        executable = Path(temporary) / 'scale'
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-no-pie',
                        '-I', str(FB), '-x', 'c++', '-', '-o', str(executable)],
                       input=SOURCE, text=True, check=True)
        subprocess.run([str(executable)], cwd=temporary, check=True)


if __name__ == '__main__':
    main()
