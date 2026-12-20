#!/usr/bin/env python3
"""Run production S3910 wire, qualification and report handling against mock IO."""
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[3] / 'xnu26/files/bsd/dev/board/ace6_s3910.c'
source = SOURCE.read_text()

package = runpy.run_path(str(HERE / 'package.py'))
arguments = package['touch_arguments']
marker = b'ace6-touch: report GPIO half_us='
assert arguments('ace6_perf=1', False, b'') == 'ace6_perf=1'
for mode in (1, 2):
    assert arguments(f'ace6_perf={mode}', True, marker).split() == [f'ace6_perf={mode}', 'ts_fast=1']
for cmd, kernel in (('ace6_perf=0', marker), ('', marker), ('xace6_perf=1', marker), ('ace6_perf=1', b'')):
    try:
        arguments(cmd, True, kernel)
    except ValueError:
        continue
    raise AssertionError('unsupported fast touch profile accepted')


def function(name):
    """Keep the implementation under test identical to the compiled driver."""
    name_at = source.index(name + '(')
    start = source.rfind('static ', 0, name_at)
    brace = source.index('{', name_at)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


head = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <algorithm>
struct ace6_touch_clock_io {
    void *ctx;
    uint32_t (*read)(void *, uint64_t);
    void (*write)(void *, uint64_t, uint32_t);
    void (*delay)(void *, uint32_t);
};
struct ace6_touch_identify {
    unsigned spi_bytes, body_bytes;
    uint8_t header[4], body[39];
};
struct ace6_touch_bitbang {
    ace6_touch_clock_io *io;
    ace6_touch_identify *result;
    unsigned transfers;
};
static uint32_t atp_rd(ace6_touch_clock_io *io, uint64_t at) { return io->read(io->ctx, at); }
static void atp_wr(ace6_touch_clock_io *io, uint64_t at, uint32_t v) { io->write(io->ctx, at, v); }
#define ACE6_SPI_STARTUP_HALF_US 10u
#define ACE6_SPI_FAST_HALF_US 1u
struct Wire {
    std::vector<uint8_t> input, output;
    unsigned mosi = 0, clock = 0, cs = 1, bits = 0, failAt = ~0u;
    uint64_t delayed = 0;
    std::vector<unsigned> delays;
};
static uint32_t wire_read(void *ctx, uint64_t at) {
    auto &w = *(Wire *)ctx;
    assert(at == 0xf130004 && w.clock && !w.cs);
    if (w.bits == w.failAt) return UINT32_MAX;
    if (!(w.bits & 7)) w.output.push_back(0);
    w.output.back() = (w.output.back() << 1) | w.mosi;
    unsigned bit = (w.input.at(w.bits / 8) >> (7 - w.bits % 8)) & 1;
    ++w.bits;
    return bit;
}
static void wire_write(void *ctx, uint64_t at, uint32_t value) {
    auto &w = *(Wire *)ctx;
    assert(value == 0 || value == 2);
    if (at == 0xf131004) w.mosi = value / 2;
    else if (at == 0xf132004) w.clock = value / 2;
    else { assert(at == 0xf133004); w.cs = value / 2; }
}
static void wire_delay(void *ctx, uint32_t us) {
    auto &w = *(Wire *)ctx;
    w.delayed += us;
    w.delays.push_back(us);
}
'''

protocol = source[source.index('#ifndef ACE6_S3910_CONTACTS_H'):source.index('// ---- TouchDiagnostics.h')]

runtime = r'''
struct Step {
    std::vector<uint8_t> tx, rx;
    uint32_t half;
    bool ok;
};
static std::vector<Step> steps;
static size_t consumed;
static uint32_t ace6_half_us = 10;
static unsigned ace6_consecutive_errors, ace6_bad, ace6_frames, ace6_down, ace6_moves, ace6_up;
static uint32_t ace6_stop_requested, ace6_touch_profile;
static uint64_t ace6_read_total_us, ace6_read_max_us;
static bool allowed = true;
static ace6_tcm_packet ace6_packet;
static ace6_tcm_info ace6_info = {1271, 2799, 10, 32, 50};
static ace6_tcm_point ace6_points[10];
static uint8_t ace6_config[ACE6_TCM_MAX];
static bool ace6_io_allowed() { return allowed; }
static void hakios_say(const char *, ...) {}
static void hakios_tl(const char *, ...) {}
static uint64_t ace6_poll_clock_us() { return 100; }
static uint32_t ace6_read(void *, uint64_t) { return 0; }
static void ace6_release_points() { memset(ace6_points, 0, sizeof(ace6_points)); }
enum { HAKIOS_TOUCH_DOWN, HAKIOS_TOUCH_MOVE, HAKIOS_TOUCH_UP };
static void hakios_touch_post(unsigned, unsigned, unsigned, unsigned) {}
static int scripted_transfer(void *, const uint8_t *tx, uint8_t *rx, size_t n) {
    assert(consumed < steps.size());
    const auto &s = steps[consumed++];
    assert(ace6_half_us == s.half && s.tx.size() == n && !memcmp(tx, s.tx.data(), n));
    if (s.ok) { assert(s.rx.size() == n); memcpy(rx, s.rx.data(), n); }
    return s.ok;
}
static void ace6_delay(void *, uint32_t) {}
static ace6_tcm_bus ace6_bus = {nullptr, scripted_transfer, ace6_delay};
'''

diagnostics = source[source.index('struct ace6_touch_diagnostics'):source.index('static int ace6_touch_format')]

setup_stubs = r'''
using vm_offset_t = uintptr_t;
using vm_size_t = size_t;
static struct { uint64_t physical, size; uintptr_t virtual_address; } ace6_maps[] = {{1, 4096, 0}};
static uintptr_t ml_io_map(uintptr_t, size_t) { return 1; }
static ace6_touch_clock_io ace6_io;
static struct {
    unsigned phase, protocol;
    struct { unsigned code; } power;
    struct { unsigned code; } clock;
    struct { const char *part; } identity;
} ace6_id;
static uint32_t ace6_mapped, ace6_session, ace6_ready;
static unsigned fastArg;
static bool ace6_touch_identify_start(ace6_touch_clock_io *, decltype(ace6_id) *) { return true; }
static const char *ace6_touch_clock_name(unsigned) { return "mock"; }
static void PE_parse_boot_argn(const char *name, uint32_t *out, size_t) {
    if (!strcmp(name, "ts_fast")) *out = fastArg;
}
#define bzero(p, n) memset(p, 0, n)
'''

tests = r'''
static void reset() {
    assert(consumed == steps.size());
    steps.clear(); consumed = 0;
    ace6_half_us = 10; ace6_consecutive_errors = 0; allowed = true;
}
static void reply(uint32_t half, uint8_t code, std::vector<uint8_t> payload) {
    steps.push_back({std::vector<uint8_t>(4, 255),
        {0xa5, code, (uint8_t)payload.size(), (uint8_t)(payload.size() >> 8)}, half, true});
    if (payload.empty()) return;
    std::vector<uint8_t> body = {0xa5, 3};
    body.insert(body.end(), payload.begin(), payload.end()); body.push_back(0x5a);
    steps.push_back({std::vector<uint8_t>(body.size(), 255), body, half, true});
}
static std::vector<uint8_t> info() {
    std::vector<uint8_t> p(38);
    auto put = [&](unsigned off, unsigned n) { p[off] = n; p[off + 1] = n >> 8; };
    put(12, 32); put(14, 50); put(32, 1271); put(34, 2799); put(36, 10);
    return p;
}
static void command(uint32_t half, uint8_t code, std::vector<uint8_t> args,
    std::vector<uint8_t> response = {}, uint8_t status = 1, bool ok = true) {
    std::vector<uint8_t> tx = {code, (uint8_t)args.size(), (uint8_t)(args.size() >> 8)};
    tx.insert(tx.end(), args.begin(), args.end());
    steps.push_back({tx, std::vector<uint8_t>(tx.size()), half, ok});
    if (ok) reply(half, status, response);
}
static void test_wire() {
    for (unsigned half : {0u, 1u, 10u}) {
        Wire w; w.input = {0x96, 0x35};
        ace6_touch_clock_io io = {&w, wire_read, wire_write, wire_delay};
        uint8_t tx[] = {0xa3, 0x5c}, rx[2] = {};
        assert(ati_wire(&io, tx, rx, 2, half));
        assert(w.output == std::vector<uint8_t>(tx, tx + 2));
        assert(!memcmp(rx, w.input.data(), 2) && !w.clock && w.cs);
        assert(w.delayed == 220 + 32 * half);
        assert(w.delays.front() == 10 && w.delays[w.delays.size() - 2] == 10 && w.delays.back() == 200);
        assert(w.delays.size() == (half ? 35 : 3));
    }
    Wire w; w.input.assign(57, 0xff);
    ace6_touch_clock_io io = {&w, wire_read, wire_write, wire_delay};
    uint8_t tx[515], rx[515]; memset(tx, 0xff, sizeof(tx));
    for (unsigned half : {0u, 1u, 10u}) {
        w = Wire{}; w.input.assign(57, 0xff);
        assert(ati_wire(&io, tx, rx, 4, half));
        io.delay(io.ctx, 200);
        assert(ati_wire(&io, tx + 4, rx + 4, 53, half));
        assert(w.delayed == 640 + 912 * half);
    }
    w = Wire{}; w.input.assign(515, 0xff);
    assert(ati_wire(&io, tx, rx, 515, 0));
    size_t writes = w.delays.size();
    assert(!ati_wire(&io, nullptr, rx, 1, 0));
    assert(!ati_wire(&io, tx, nullptr, 1, 0));
    assert(!ati_wire(&io, tx, rx, 0, 0) && !ati_wire(&io, tx, rx, 516, 0));
    assert(w.delays.size() == writes);
    w = Wire{}; w.input.assign(4, 0xff); w.failAt = 5;
    assert(!ati_wire(&io, tx, rx, 4, 0) && w.cs && !w.clock);
    w = Wire{}; w.input.assign(8, 0xff);
    ace6_touch_identify id = {}; ace6_touch_bitbang bus = {&io, &id, 0};
    ace6_half_us = 0;
    assert(ati_transfer(&bus, tx, rx, 4) && ati_transfer(&bus, tx, rx, 4));
    assert(w.delayed == 2 * (220 + 64 * 10));
    assert(!ati_transfer(&bus, tx, rx, 4) && id.spi_bytes == 8);
}
static void test_qualification() {
    reset(); command(0, 0x20, {}, info());
    assert(ace6_select_report_clock() && ace6_half_us == 0);
    // Every geometry or payload mismatch forces a fresh read at the next rate.
    for (unsigned off : {12u, 14u, 32u, 34u, 36u}) {
        reset(); auto mismatch = info(); ++mismatch[off];
        command(0, 0x20, {}, mismatch); command(1, 0x20, {}, info());
        assert(ace6_select_report_clock() && ace6_half_us == 1);
    }
    reset(); command(0, 0x20, {}, {}, 1, false); command(1, 0x20, {}, {}, 1, false);
    command(10, 0x20, {}, info());
    assert(ace6_select_report_clock() && ace6_half_us == 10);
    reset(); command(0, 0x20, {}, {}, 0x10);
    assert(!ace6_select_report_clock() && ace6_half_us == 10);
    reset(); allowed = false; command(0, 0x20, {}, {}, 1, false);
    assert(!ace6_select_report_clock() && ace6_half_us == 10);
    reset();
    for (unsigned half : {0u, 1u, 10u}) command(half, 0x20, {}, {});
    assert(!ace6_select_report_clock() && ace6_half_us == 10);
}
static void test_setup() {
    for (unsigned fast : {0u, 1u}) for (bool enableOk : {false, true}) {
        reset(); fastArg = fast; ace6_ready = 0;
        command(10, 6, {0x11}); command(10, 0x20, {}, info());
        command(10, 0x24, {0x11, 2, 0}); command(10, 0x24, {1, 1, 0});
        std::vector<uint8_t> config(32);
        memcpy(config.data(), ace6_tcm_layout, sizeof(ace6_tcm_layout));
        command(10, 0x26, config); command(10, 0x25, {}, config);
        if (fast) command(0, 0x20, {}, info());
        command(10, 5, {0x11}, {}, 1, enableOk);
        assert(ace6_setup() == enableOk && ace6_ready == enableOk);
        assert(ace6_half_us == (fast && enableOk ? 0 : 10));
        assert(consumed == steps.size());
    }
}
static void test_reports() {
    reset(); ace6_half_us = 0; ace6_touch_profile = 0;
    auto report = std::vector<uint8_t>(50);
    for (unsigned i = 0; i < 10; ++i) report[5 * i] = i;
    unsigned bad = ace6_bad, frames = ace6_frames;
    for (unsigned i = 0; i < 2; ++i) {
        reply(0, 0x11, {}); ace6_poll();
        assert(ace6_half_us == 0 && ace6_consecutive_errors == i + 1);
    }
    reply(0, 0x11, report); ace6_poll();
    assert(!ace6_consecutive_errors && ace6_frames == frames + 1);
    for (unsigned half : {0u, 1u}) {
        for (unsigned i = 0; i < 3; ++i) {
            steps.push_back({std::vector<uint8_t>(4, 255), {}, half, false});
            ace6_poll();
            assert(ace6_half_us == (i < 2 ? half : (half ? 10 : 1)));
        }
    }
    for (unsigned i = 0; i < 4; ++i) { reply(10, 0x11, {}); ace6_poll(); }
    assert(ace6_half_us == 10 && ace6_bad == bad + 12);
    reply(10, 0x11, report); ace6_poll();
    assert(ace6_frames == frames + 2 && !ace6_consecutive_errors);
    reset();
}
int main() {
    test_wire(); test_qualification(); test_setup(); test_reports();
    puts("S3910 GPIO timing, startup, qualification, single enable and report errors passed");
}
'''

# Adapt C's implicit void-pointer conversion for the C++ test container.
startup_transfer = function('ati_transfer').replace('*b=ctx;', '*b=(struct ace6_touch_bitbang *)ctx;')
program = (head + function('ati_pin') + function('ati_output') + function('ati_wire') + startup_transfer
           + protocol + runtime + diagnostics + 'static ace6_touch_diagnostics ace6_diag;\n'
           + function('ace6_cmd') + function('ace6_select_report_clock') + function('ace6_report_failed')
           + setup_stubs + function('ace6_setup') + function('ace6_poll') + tests)
with tempfile.TemporaryDirectory(prefix='ace6-touch-test-') as temp:
    path = Path(temp)
    (path / 'touch.cpp').write_text(program)
    subprocess.run([os.environ.get('CXX', 'clang++'), '-std=c++17', '-O1', '-g',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    str(path / 'touch.cpp'), '-o', str(path / 'test')], check=True)
    subprocess.run([str(path / 'test')], check=True)
