#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the Direct Metal S3910 wire and poll deadlines without hardware."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SOURCE = (ROOT / 'xnu26/files/bsd/dev/board/ace6_s3910.c').read_text()


def section(start, end):
    begin = SOURCE.index(start)
    return SOURCE[begin:SOURCE.index(end, begin)]


STUBS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
struct ace6_touch_clock_io {
    void *ctx;
    void (*delay)(void *, uint32_t);
};
static unsigned elapsed, edges, cs, clk;
static bool allowed = true, failed;
static void wait_us(void *ctx, uint32_t us) { (void)ctx; elapsed += us; }
static struct ace6_touch_clock_io ace6_io = {NULL, wait_us};
static bool ace6_io_allowed(void) { return allowed; }
static unsigned ati_pin(unsigned pin) { return pin; }
static void ati_output(struct ace6_touch_clock_io *io, unsigned pin, unsigned high) {
    assert(io == &ace6_io);
    if (pin == 51) cs = high;
    if (pin == 50) { clk = high; edges += high; }
}
static uint32_t atp_rd(struct ace6_touch_clock_io *io, unsigned address) {
    assert(io == &ace6_io && address == 48 + 4 && !cs && clk);
    return failed ? UINT32_MAX : 1;
}
"""

TEST = r"""
int main(void) {
    uint8_t tx[53] = {0}, rx[53] = {0};
    assert(ace6_transfer(NULL, tx, rx, 4));
    assert(elapsed == 220 + 4 * 16 * 10 && edges == 32 && cs && !clk);
    elapsed = edges = 0;
    assert(ace6_report_transfer(NULL, tx, rx, 4));
    assert(ace6_report_transfer(NULL, tx, rx, 53));
    assert(elapsed == 440 + 57 * 16 * 2 && edges == 456 && cs && !clk);
    for (unsigned i = 0; i < sizeof(rx); ++i) assert(rx[i] == 255);
    failed = true;
    assert(!ace6_report_transfer(NULL, tx, rx, 4) && cs && !clk);
    allowed = false;
    edges = 0;
    assert(!ace6_report_transfer(NULL, tx, rx, 4) && !edges);
    bool active = false;
    uint64_t last = 0, next = 0;
    assert(ace6_poll_next_sleep_us(0, 0, false, false, &last, &next, &active) == 8000);
    assert(ace6_poll_next_sleep_us(8000, 11000, true, true, &last, &next, &active) == 2000);
    assert(ace6_poll_next_sleep_us(13000, 13100, false, true, &last, &next, &active) == 1900);
    assert(ace6_poll_next_sleep_us(15000, 15000, true, false, &last, &next, &active) == 2000);
    assert(ace6_poll_next_sleep_us(215000, 215000, false, false, &last, &next, &active) == 8000);
}
"""


if __name__ == '__main__':
    code = '\n'.join([
        STUBS,
        section('static int ati_wire(', 'static int ati_transfer('),
        section('static int ace6_transfer(', 'static struct ace6_tcm_bus ace6_bus'),
        section('static int ace6_report_transfer(', 'static void ace6_release_points('),
        section('#define ACE6_ACTIVE_POLL_US', 'static bool ace6_any_down'),
        section('static uint32_t ace6_poll_next_sleep_us', '#if defined(ACE6_FULL_PERFORMANCE)'),
        TEST,
    ])
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'touch-poll'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c',
                        '-', '-o', exe], input=code, text=True, check=True)
        subprocess.run([exe], check=True)
    print('PASS: S3910 transfer timing, error cleanup and poll deadlines')
