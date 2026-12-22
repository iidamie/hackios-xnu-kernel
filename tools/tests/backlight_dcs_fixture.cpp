#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

#define TUNABLE(type, name, key, initial) type name = initial
#define __printflike(a, b)
#define NSEC_PER_USEC 1000u
#define kMillisecondScale 1000000u

using vm_offset_t = uintptr_t;
using IOLock = int;
using thread_call_param_t = void *;
using thread_call_t = void (*)(void *, void *);

static uint32_t gFBIdleProbe;
static uint64_t now;
static uint64_t next_call;
static unsigned sleeps;
static int32_t saved_dbv;
static IOLock lock;

extern "C" {
uint32_t annibale_bl_trace;
void annibale_tl(const char *, ...) {}
bool annibale_backlight_load(uint32_t *dbv, uint32_t *)
{
    if (saved_dbv < 0) return false;
    *dbv = static_cast<uint32_t>(saved_dbv);
    return true;
}
}

static void IOLog(const char *, ...) {}
static uint64_t mach_absolute_time() { return now; }
static uint64_t micros(uint64_t ticks) { return ticks / NSEC_PER_USEC; }
static void absolutetime_to_nanoseconds(uint64_t ticks, uint64_t *ns) { *ns = ticks; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *ticks) { *ticks = ns; }
static void clock_interval_to_deadline(uint32_t delay, uint32_t scale, uint64_t *deadline)
{
    *deadline = now + static_cast<uint64_t>(delay) * scale;
}
static void IODelay(uint32_t us) { now += us * NSEC_PER_USEC; }
static void IOSleep(uint32_t ms) { ++sleeps; now += ms * kMillisecondScale; }
static IOLock *IOLockAlloc() { return &lock; }
static void IOLockLock(IOLock *) {}
static void IOLockUnlock(IOLock *) {}
static thread_call_t thread_call_allocate(thread_call_t call, void *) { return call; }
static void thread_call_enter(thread_call_t) { next_call = now; }
static void thread_call_enter_delayed(thread_call_t, uint64_t deadline) { next_call = deadline; }
static vm_offset_t ml_io_map(vm_offset_t addr, unsigned long) { return addr; }
static bool flip_resume_probe_locked(const char *, bool) { return true; }
static unsigned FLIP_INTF(unsigned) { return 0; }
static uint32_t flip_rd(unsigned) { return now / (8333 * NSEC_PER_USEC); }

#define __builtin_arm_dsb(bits) __atomic_thread_fence(__ATOMIC_SEQ_CST)

#include "compiled-dcs.inc"

static std::array<uint32_t, DCS_DSI_SIZE / sizeof(uint32_t)> registers;
static std::vector<uint32_t> fifo;
static std::vector<uint32_t> panel_writes;
static uint32_t dbv;
static uint32_t power;
static uint32_t max_readback;
static bool readback_cleared;
static bool drop_readback;
static bool dma_timeout;
struct PowerPacket {
    uint32_t header;
    uint64_t time;
};
static std::vector<PowerPacket> power_packets;

static uint32_t dcs_rd(uint32_t off) { return registers.at(off / 4); }

static void dcs_wr(uint32_t off, uint32_t value)
{
    auto &reg = registers.at(off / 4);
    if (off == DSI_INT_CTRL) {
        reg = (reg & DSI_INT_DMA_DONE & ~value) | (value & DSI_INT_ENABLES);
        return;
    }
    reg = value;
    switch (off) {
    case DSI_TPG_FIFO:
        fifo.push_back(value);
        break;
    case DSI_TPG_FIFO_RESET:
        if (value == 1) fifo.clear();
        break;
    case DSI_RDBK_DATA_CTRL:
        if (value == 1) {
            registers[DSI_RDBK_DATA0 / 4] = 0;
            readback_cleared = true;
        }
        break;
    case DSI_DMA_SW_TRIGGER:
        if (dma_timeout) break;
        registers[DSI_INT_CTRL / 4] |= DSI_INT_DMA_DONE;
        assert(fifo.size() == 2);
        switch ((fifo[0] >> 16) & 0xff) {
        case 0x37:
            max_readback = fifo[0] & 0xff;
            readback_cleared = false;
            break;
        case 0x06:
            assert(readback_cleared);
            if (drop_readback) break;
            if ((fifo[0] & 0xff) == 0x0a) {
                assert(max_readback == 1);
                registers[DSI_RDBK_DATA0 / 4] = (0x21u << 24) | (power << 16);
            } else {
                assert((fifo[0] & 0xff) == 0x52 && max_readback == 2);
                registers[DSI_RDBK_DATA0 / 4] = (0x22u << 24) | (dbv << 8);
            }
            break;
        case 0x39:
            assert(dcs_rd(DSI_DMA_CMD_LENGTH) == 8 && fifo[0] == 0xc0390003);
            assert((fifo[1] & 0xff) == 0x51 && (fifo[1] >> 24) == 0xff);
            dbv = ((fifo[1] >> 8) & 0xff) << 8 | ((fifo[1] >> 16) & 0xff);
            panel_writes.push_back(dbv);
            break;
        case 0x05:
        case 0x15: {
            assert(dcs_rd(DSI_DMA_CMD_LENGTH) == 4 && fifo[1] == 0);
            uint32_t cmd = fifo[0] & 0xff;
            uint32_t type = (fifo[0] >> 16) & 0xff;
            bool wake = cmd == 0x11 || cmd == 0x29;
            assert(fifo[0] == (0x80000000u | (wake ? 0x00150000u : 0x00050000u) | cmd));
            assert(((dcs_rd(DSI_DMA_CTRL) & DSI_DMA_LOW_POWER) != 0) == wake);
            assert(type == (wake ? 0x15u : 0x05u));
            assert(dbv == 0);
            power_packets.push_back({fifo[0], now});
            switch (cmd) {
            case 0x28: power &= ~0x04u; break;
            case 0x10: power &= ~0x10u; break;
            case 0x11: power |= 0x10u; break;
            case 0x29: power |= 0x04u; break;
            default: assert(false);
            }
            break;
        }
        default:
            assert(false);
        }
        break;
    }
}

static void reset(unsigned mode, uint32_t boot_dbv = 0x4c4)
{
    gDcs = mode;
    dcs = {};
    panelPower = {};
    now = 200 * kMillisecondScale;
    next_call = 0;
    sleeps = 0;
    saved_dbv = -1;
    registers.fill(0);
    registers[DSI_HW_VERSION / 4] = 0x20090000;
    registers[DSI_CTRL / 4] = DSI_CTRL_ON;
    registers[DSI_TRIG_CTRL / 4] = DSI_TRIG_DMA_SW;
    registers[DSI_DMA_CTRL / 4] = DSI_DMA_CLEAR;
    registers[DSI_REG_390 / 4] = DSI_390_FIFO_CLEAR;
    fifo.clear();
    panel_writes.clear();
    power_packets.clear();
    dbv = boot_dbv;
    power = 0x9c;
    drop_readback = dma_timeout = false;
    dcs_start();
}

static void run()
{
    if (now < next_call) now = next_call;
    dcs_run(nullptr, nullptr);
}

int main()
{
    assert(gDcs == 0);
    reset(0);
    assert(!MiniIOMobileFramebufferDCS(0) && panel_writes.empty() && dcs_restore_firmware());
    puts("PASS disabled_without_boot_arg");

    for (unsigned mode : {1u, 2u}) {
        reset(mode);
        run();
        assert(panel_writes.empty() && dcs_state() == DCS_OFF && dbv == 0x4c4);
    }
    puts("PASS controller_and_readback_modes_leave_brightness_alone");

    reset(3, 0x666);
    run();
    assert((panel_writes == std::vector<uint32_t>{0x666, 0x200, 0x666}));
    assert(dcs_state() == DCS_OFF && dbv == 0x666);
    puts("PASS diagnostic_writes_are_read_back_and_firmware_level_is_restored");

    reset(4);
    saved_dbv = 0x345;
    run();
    assert(dcs_state() == DCS_READY && dbv == 0x345);
    assert(MiniIOMobileFramebufferDCS(0));
    dcs_run(nullptr, nullptr);
    assert(dbv == 0x345);
    run();
    assert(dbv == 0 && dcs.sent == 0);
    assert(MiniIOMobileFramebufferDCS(0x321));
    assert(MiniIOMobileFramebufferDCS(0x123));
    run();
    assert((panel_writes == std::vector<uint32_t>{0x345, 0, 0x123}));
    puts("PASS off_and_coalesced_relight_follow_the_refresh_limit");

    assert(MiniIOMobileFramebufferDCS(0xffe));
    run();
    assert(dbv == 0xdbb);
    puts("PASS live_requests_are_limited_to_the_normal_range");

    reset(4, 1);
    assert(MiniIOMobileFramebufferDCS(1));
    run();
    assert(dbv == 8 && MiniIOMobileFramebufferDCSWanted() == 8);
    assert(MiniIOMobileFramebufferDCS(0));
    run();
    assert(dbv == 0);
    assert(MiniIOMobileFramebufferDCS(8));
    run();
    assert(dbv == 8);
    assert(dcs_restore_firmware() && dbv == 1);
    assert((panel_writes == std::vector<uint32_t>{8, 0, 8, 1}));
    puts("PASS stock_minimum_stays_distinct_from_off_and_firmware_dbv");

    reset(4, 0xe01);
    assert(MiniIOMobileFramebufferDCS(0));
    run();
    assert((panel_writes == std::vector<uint32_t>{0}));
    unsigned prior_sleeps = sleeps;
    assert(dcs_restore_firmware());
    assert(dbv == 0xe01 && sleeps == prior_sleeps && !dcs.restore);
    assert(dcs_rd(DSI_DMA_CTRL) == DSI_DMA_CLEAR && dcs_rd(DSI_REG_390) == DSI_390_FIFO_CLEAR);
    puts("PASS early_off_avoids_intermediate_write_and_handback_restores_exact_dbv");

    reset(4);
    drop_readback = true;
    registers[DSI_RDBK_DATA0 / 4] = 0x219c0000;
    run();
    assert(panel_writes.empty() && dcs_state() == DCS_FAILED);
    assert(!MiniIOMobileFramebufferDCS(0) && dcs_restore_firmware());
    puts("PASS missing_readback_cannot_reuse_stale_panel_state");

    reset(4);
    power = 0x1c;
    run();
    assert(panel_writes.empty() && dcs_state() == DCS_FAILED);
    puts("PASS unexpected_power_mode_blocks_writes");

    reset(4);
    run();
    dcs.sending = true;
    assert(!dcs_restore_firmware() && panel_writes.size() == 1);
    puts("PASS handback_rejects_unrestored_command_registers_even_when_idle");

    reset(4);
    run();
    assert(dbv == 0x666);
    dma_timeout = true;
    prior_sleeps = sleeps;
    assert(!dcs_restore_firmware());
    assert(sleeps == prior_sleeps && dcs_state() == DCS_FAILED && dcs.restore);
    puts("PASS handback_timeout_fails_without_sleeping_or_discarding_state");

    assert(gPanelSleep == 0);
    reset(4);
    assert(MiniIOMobileFramebufferDCS(0));
    run();
    panel_power_hold_scanout(true);
    assert(panel_power_sleep_locked());
    assert(power_packets.size() == 2 && power_packets[0].header == 0x80050028 &&
           power_packets[1].header == 0x80050010);
    assert(power_packets[1].time - power_packets[0].time >= 20 * kMillisecondScale);
    assert(now - power_packets[1].time >= 120 * kMillisecondScale);
    assert(!panelPower.displayOn && (power & 0x14) == 0);
    assert(MiniIOMobileFramebufferDCS(0x123));
    uint32_t checks = dcs.checks;
    run();
    dcs_check(nullptr, nullptr);
    assert(dbv == 0 && dcs.checks == checks && panel_power_holds_scanout());
    drop_readback = true;
    assert(!panel_power_wake_locked());
    assert(panel_power_holds_scanout() && !panelPower.displayOn);
    assert(dcs_state() == DCS_READY && !dcs.canRead);
    assert(power_packets.size() == 4 && power_packets[2].header == 0x80150011 &&
           power_packets[3].header == 0x80150029);
    assert(power_packets[3].time - power_packets[2].time >= 120 * kMillisecondScale);
    assert(now - power_packets[3].time >= 20 * kMillisecondScale);
    drop_readback = false;
    assert(panel_power_wake_locked() && panelPower.displayOn && dcs.canRead);
    panel_power_hold_scanout(false);
    run();
    assert(dbv == 0x123);
    puts("PASS panel_sleep_and_wake_packets_and_delays_hold_back_brightness_until_verified");

    reset(4);
    assert(MiniIOMobileFramebufferDCS(0));
    run();
    panelPower.handback = true;
    assert(MiniIOMobileFramebufferDCS(0x345));
    run();
    assert(dbv == 0 && dcs_restore_firmware() && dbv == 0x4c4);
    puts("PASS orderly_return_stops_brightness_worker_before_firmware_restore");
}
