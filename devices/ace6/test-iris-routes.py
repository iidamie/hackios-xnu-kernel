#!/usr/bin/env python3
"""Exercise the PLQ110 Iris route allocator against emulated Apps SMMU registers.

Based on the existing_iris regression in K90 hackios-xnu-kernel 80ace494,
tools/tests/test-annibale-iris-smmu.py. No device or firmware required.
"""
from pathlib import Path
import subprocess
import tempfile

BSD = Path(__file__).resolve().parents[2] / 'xnu26/files/bsd'
DRIVER = BSD / 'dev/annibale'
HARNESS = '''
#define ANNIBALE_IRIS_HOST_TEST 1
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "annibale_iris_private.h"

struct iris_controller g_iris;
static uint32_t regs[IRIS_APPS_SMMU_SIZE / 4];
static unsigned writes;

static uint32_t mmio_r32(vm_offset_t base, uint32_t offset)
{
    assert(!base && offset < sizeof(regs) && offset % 4 == 0);
    return regs[offset / 4];
}

static void mmio_w32(vm_offset_t base, uint32_t offset, uint32_t value)
{
    assert(!base && offset < sizeof(regs) && offset % 4 == 0);
    regs[offset / 4] = value;
    writes++;
}

void iris_sleep_us(uint32_t us) { (void)us; }
static bool iris_smmu_tlb_sync(void) { return true; }

#include "routes.inc"

/* Four banks leave one candidate (2), one busy bank (1) and the bypass bank (3). */
static void reset(void)
{
    memset(&g_iris, 0, sizeof(g_iris));
    memset(regs, 0, sizeof(regs));
    regs[(4096 + IRIS_SMMU_GR1_CBAR(1)) / 4] = 0x30000;
    writes = 0;
}

static void route(unsigned slot, uint32_t match)
{
    regs[IRIS_SMMU_SMR(slot) / 4] = match;
    regs[IRIS_SMMU_S2CR(slot) / 4] = 0x302;
}

static void check(bool expected)
{
    assert(iris_smmu_setup_routes(4096, 2, 8, 4, 0x9000) == expected);
    assert(g_iris.smmu_ready == expected);
    if (!expected) assert(writes == 0 && !g_iris.smmu_owned);
}

int main(void)
{
    reset();
    route(4, 0x80001940);
    route(5, 0x80001947);
    check(true);
    assert(g_iris.smmu_smr_non_pix == 4 && g_iris.smmu_smr_pix == 5);

    reset();
    route(4, 0x1940); /* Invalid SMR with stale S2CR */
    check(true);
    assert(g_iris.smmu_smr_non_pix == 0 && g_iris.smmu_smr_pix == 1);

    for (unsigned other = 3; other <= 5; other += 2) {
        reset();
        route(4, 0x80001940);
        route(other, 0x80001400);
        check(false);
    }
    reset();
    route(4, 0x80001947);
    route(5, 0x80001947);
    check(false);
    reset();
    route(4, 0x80071943); /* Mask matches both Iris SIDs */
    check(false);
    return 0;
}
'''


def main():
    source = (DRIVER / 'annibale_iris_hw.c').read_text()
    start = source.index('static bool\niris_smmu_setup_routes(')
    end = source.index('\n}\n', start) + 3
    mask = next(line for line in source.splitlines() if line.startswith('#define IRIS_PTE_ADDR_MASK '))
    routes = source[start:end].replace('__asm__ volatile("dsb sy" ::: "memory");',
                                       '__atomic_thread_fence(__ATOMIC_SEQ_CST);')
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        # Linux lacks Darwin's ioctl header. The route allocator uses no ioctls.
        (work / 'sys').mkdir()
        (work / 'sys/ioccom.h').touch()
        (work / 'routes.inc').write_text(mask + '\n' + routes)
        (work / 'test.c').write_text(HARNESS)
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-no-pie',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I.', '-I', BSD, '-I', DRIVER, 'test.c', '-o', 'test'], cwd=work, check=True)
        subprocess.run(['./test'], cwd=work, check=True)
    print('PASS: Iris route reuse, invalid entries, shared banks, duplicate and masked SIDs')


if __name__ == '__main__':
    main()
