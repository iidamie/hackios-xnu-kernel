/* SPDX-License-Identifier: MIT */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <kern/thread_call.h>
#include <machine/machine_routines.h>
#include <sys/ace6_battery.h>
#include <vm/memory_types.h>

#include "kernel.h"
#include "board.h"
#define HAKIOS_MMIO_SYNC
#include "mmio.h"
#include "Ace6PowerSpmi.h"
#include "Ace6BoardThermals.h"
#include "ace6_usbtemp.h"

extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);
extern void hakios_tl(const char *, ...) __printflike(1, 2);
extern kern_return_t gic_v3_spi_attach(uint32_t, bool, void (*)(void *, uint32_t), void *);
extern void gic_v3_spi_mask(uint32_t);
extern void gic_v3_spi_detach(uint32_t);

/* PLQ110 live FDT: PMK8550 SID 0, ADC5 SDAM0 at 0x9000,
 * PMIC arbiter bus 0 and AP execution environment 0. */
enum {
	SDAM0_PPID = 0x090,
	PMIH010X_USB_TEMP_LEFT_PPID = 0x78d, PMIH010X_USB_TEMP_RIGHT_PPID = 0x799,
	PMIH010X_MOS_BTB_PPID = 0x796, /* GPIO15 on SID 7 at 0x9600. */
	PM8550_GPIO04_PPID = 0x18b, /* GPIO4 on SID 1 at 0x8b00. */
};

/* PLQ110 FDT: bus 0 periph_irq is PDC pin 1, level high. The first
 * qcom,pdc-ranges tuple maps pin 0 to SPI 0x2e9 (before GIC's SPI bias). */
enum {
	PDC_BASE = 0x0b220000, PDC_VERSION = 0x1000, PDC_PIN = 1,
	PDC_CONFIG = 0x110 + 4 * PDC_PIN, PDC_ENABLE_BANK = 0x10,
	PDC_SPI = 0x2e9 + PDC_PIN, PDC_INTID = PDC_SPI + 32,
	PDC_SPI_CONFIG = 0x164400f0 + 4 * (PDC_SPI / 32),
	PDC_LEVEL_HIGH = 4, PDC_TYPE_MASK = 7, PDC_ENABLE = 8,
	PDC_VERSION_3_2 = 0x30200,
	SDAM_IRQ = 1u << 1, SPMI_IRQ_TYPE = 0x11, SPMI_IRQ_LATCHED_CLR = 0x14,
	SPMI_IRQ_EN_SET = 0x15, SPMI_IRQ_EN_CLR = 0x16,
	ARB_IRQ_ACCESS = 0x100, ARB_IRQ_STATUS = 0x104, ARB_IRQ_CLEAR = 0x108,
};

struct usbtemp_spmi {
	vm_offset_t observer, writer, reader;
	unsigned apid;
};

static struct usbtemp_spmi sdam;
static thread_call_t sampler;
static struct {
	vm_offset_t pdc, spi_config;
	uint32_t config, enable_bank, spi_mode, arb_access;
	uint8_t type[3], enabled;
	bool attached, pdc_changed, own_enable_bank, pmic_saved;
	unsigned delivered, masked;
} adc_irq;
static uintptr_t generation;
static uint64_t sampled_at;
static bool active, valid, battery_present;
static enum ace6_adc_result previous_result;
static struct ace6_ntc sample[2];
static struct ace6_usbtemp_policy policy;
static bool btb_enabled;
static struct ace6_ufcs_btb_sample btb_sample;
static bool board_thermals_enabled;
static uint64_t board_thermals_due;
static struct ace6_board_thermals board_thermals;
static LCK_GRP_DECLARE(usbtemp_group, "ace6-usbtemp");
static LCK_MTX_DECLARE(usbtemp_lock, &usbtemp_group);

static uint64_t
usbtemp_now_us(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_USEC;
}

static void
usbtemp_wait_us(unsigned interval)
{
	uint64_t deadline;
	clock_interval_to_deadline(interval, NSEC_PER_USEC, &deadline);
	assert_wait_deadline((event_t)&sampler, THREAD_UNINT, deadline);
	thread_block(THREAD_CONTINUE_NULL);
}

static unsigned
usbtemp_irq_sequence(void)
{
	return __atomic_load_n(&adc_irq.delivered, __ATOMIC_ACQUIRE);
}

static bool
usbtemp_irq_masked(void)
{
	return __atomic_load_n(&adc_irq.masked, __ATOMIC_ACQUIRE) != 0;
}

static void
usbtemp_wait_completion(unsigned interval, unsigned irq)
{
	if (!adc_irq.attached || usbtemp_irq_masked()) {
		usbtemp_wait_us(interval < ACE6_ADC_POLL_US ? interval : ACE6_ADC_POLL_US);
		return;
	}
	uint64_t deadline;
	clock_interval_to_deadline(interval, NSEC_PER_USEC, &deadline);
	assert_wait_deadline((event_t)&adc_irq.delivered, THREAD_UNINT, deadline);
	if (usbtemp_irq_sequence() != irq || usbtemp_irq_masked())
		clear_wait(current_thread(), THREAD_AWAKENED);
	thread_block(THREAD_CONTINUE_NULL);
}

static bool
usbtemp_spmi_read(void *ctx, uint8_t reg, uint8_t *bytes, unsigned count)
{
	const struct usbtemp_spmi *bus = ctx;
	boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
	hakios_spmi_lock();
	const char *error = hakios_spmi_read(bus->reader, reg, bytes, count);
	hakios_spmi_unlock();
	ml_set_interrupts_enabled(interrupts);
	return error == NULL;
}

static bool
usbtemp_spmi_write(void *ctx, uint8_t reg, const uint8_t *bytes, unsigned count)
{
	const struct usbtemp_spmi *bus = ctx;
	boolean_t interrupts = ml_set_interrupts_enabled(FALSE);
	hakios_spmi_lock();
	const char *error = hakios_spmi_write_bytes(bus->writer, reg, bytes, count);
	hakios_spmi_unlock();
	ml_set_interrupts_enabled(interrupts);
	return error == NULL;
}

static struct ace6_adc_io adc = {
	.ctx = &sdam, .read = usbtemp_spmi_read, .write = usbtemp_spmi_write,
	.now_us = usbtemp_now_us, .wait_us = usbtemp_wait_us,
	.irq_sequence = usbtemp_irq_sequence, .wait_completion = usbtemp_wait_completion,
};

static void
usbtemp_interrupt(void *context __unused, uint32_t intid)
{
	const bool ours = (rd(sdam.writer + ARB_IRQ_STATUS) & SDAM_IRQ) != 0;
	if (ours) wr(sdam.writer + ARB_IRQ_CLEAR, SDAM_IRQ);
	if (!ours || !ace6_adc_write_byte(&adc, SPMI_IRQ_LATCHED_CLR, SDAM_IRQ)) {
		/* Never acknowledge another APID on the shared parent. Wake the
		 * worker so it can switch to slot polling if delivery stops. */
		gic_v3_spi_mask(intid);
		__atomic_store_n(&adc_irq.masked, 1, __ATOMIC_RELEASE);
	} else {
		__atomic_add_fetch(&adc_irq.delivered, 1, __ATOMIC_RELEASE);
	}
	/* The worker checks the SDAM slot before treating the wake as EOC. */
	thread_wakeup((event_t)&adc_irq.delivered);
}

static void
usbtemp_irq_stop(void)
{
	if (adc_irq.attached) gic_v3_spi_detach(PDC_INTID);
	if (adc_irq.pdc_changed) {
		wr(adc_irq.pdc + PDC_CONFIG, adc_irq.config);
		if (adc_irq.own_enable_bank) {
			uint32_t bank = rd(adc_irq.pdc + PDC_ENABLE_BANK);
			wr(adc_irq.pdc + PDC_ENABLE_BANK, (bank & ~(1u << PDC_PIN)) | adc_irq.enable_bank);
		}
		const uint32_t bit = 1u << (PDC_SPI % 32);
		uint32_t spi_mode = rd(adc_irq.spi_config);
		wr(adc_irq.spi_config, (spi_mode & ~bit) | adc_irq.spi_mode);
	}
	if (adc_irq.pmic_saved) {
		const uint8_t irq = SDAM_IRQ;
		bool restored = ace6_adc_write_byte(&adc, SPMI_IRQ_EN_CLR, irq);
		wr(sdam.writer + ARB_IRQ_CLEAR, SDAM_IRQ);
		restored = ace6_adc_write_byte(&adc, SPMI_IRQ_LATCHED_CLR, irq) && restored;
		restored = usbtemp_spmi_write(&sdam, SPMI_IRQ_TYPE, adc_irq.type, sizeof(adc_irq.type)) && restored;
		wr(sdam.writer + ARB_IRQ_ACCESS, adc_irq.arb_access);
		if (adc_irq.enabled & SDAM_IRQ)
			restored = ace6_adc_write_byte(&adc, SPMI_IRQ_EN_SET, irq) && restored;
		if (!restored) hakios_tl("ace6-usbtemp: failed to restore SDAM0 IRQ registers\n");
	}
	ace6_power_spmi_unmap(adc_irq.spi_config, sizeof(uint32_t));
	ace6_power_spmi_unmap(adc_irq.pdc, PDC_VERSION + sizeof(uint32_t));
	memset(&adc_irq, 0, sizeof(adc_irq));
}

static bool
usbtemp_irq_start(void)
{
	vm_offset_t core = ml_io_map_unmappable(ACE6_POWER_SPMI_CORE, ACE6_POWER_SPMI_CORE_BYTES, VM_WIMG_IO);
	if (!core) return false;
	const uint32_t channel = rd(core + ARB_V7_CHANNEL(sdam.apid));
	ace6_power_spmi_unmap(core, ACE6_POWER_SPMI_CORE_BYTES);
	/* The writer's EE must also own interrupt delivery for this APID. */
	if (sdam.apid != 593 || SPMI_ID_OF(channel) != SDAM0_PPID || !(channel & ARB_CHANNEL_INTERRUPTS))
		return false;
	adc_irq.pdc = ml_io_map_unmappable(PDC_BASE, PDC_VERSION + sizeof(uint32_t), VM_WIMG_IO);
	adc_irq.spi_config = ml_io_map_unmappable(PDC_SPI_CONFIG, sizeof(uint32_t), VM_WIMG_IO);
	if (!adc_irq.pdc || !adc_irq.spi_config ||
	    !usbtemp_spmi_read(&sdam, SPMI_IRQ_TYPE, adc_irq.type, sizeof(adc_irq.type)) ||
	    !usbtemp_spmi_read(&sdam, SPMI_IRQ_EN_SET, &adc_irq.enabled, 1)) return false;
	const uint32_t version = rd(adc_irq.pdc + PDC_VERSION);
	if (!version || version == UINT32_MAX) return false;
	adc_irq.arb_access = rd(sdam.writer + ARB_IRQ_ACCESS);
	adc_irq.pmic_saved = true;

	uint8_t type[] = { adc_irq.type[0] | SDAM_IRQ, adc_irq.type[1] | SDAM_IRQ, adc_irq.type[2] & ~SDAM_IRQ };
	if (!ace6_adc_write_byte(&adc, SPMI_IRQ_EN_CLR, SDAM_IRQ) ||
	    !usbtemp_spmi_write(&sdam, SPMI_IRQ_TYPE, type, sizeof(type))) return false;
	wr(sdam.writer + ARB_IRQ_CLEAR, SDAM_IRQ);

	const uint32_t bit = 1u << (PDC_SPI % 32);
	uint32_t spi_mode = rd(adc_irq.spi_config);
	adc_irq.spi_mode = spi_mode & bit;
	adc_irq.config = rd(adc_irq.pdc + PDC_CONFIG);
	adc_irq.own_enable_bank = version < PDC_VERSION_3_2;
	adc_irq.pdc_changed = true;
	wr(adc_irq.spi_config, spi_mode | bit);
	uint32_t config = (adc_irq.config & ~PDC_TYPE_MASK) | PDC_LEVEL_HIGH;
	if (!adc_irq.own_enable_bank) config |= PDC_ENABLE;
	wr(adc_irq.pdc + PDC_CONFIG, config);
	if (adc_irq.own_enable_bank) {
		uint32_t bank = rd(adc_irq.pdc + PDC_ENABLE_BANK);
		adc_irq.enable_bank = bank & (1u << PDC_PIN);
		wr(adc_irq.pdc + PDC_ENABLE_BANK, bank | (1u << PDC_PIN));
	}
	if (gic_v3_spi_attach(PDC_INTID, false, usbtemp_interrupt, NULL) != KERN_SUCCESS) return false;
	adc_irq.attached = true;
	wr(sdam.writer + ARB_IRQ_ACCESS, 1);
	const uint8_t enable[] = { SDAM_IRQ, SDAM_IRQ };
	return usbtemp_spmi_write(&sdam, SPMI_IRQ_LATCHED_CLR, enable, sizeof(enable));
}

static bool
usbtemp_spmi_map(struct usbtemp_spmi *bus, uint16_t ppid)
{
	if (!ace6_power_spmi_map(ppid, &bus->observer, &bus->writer, &bus->apid)) return false;
	bus->reader = bus->observer + ARB_V7_OBSERVER_CHANNEL * bus->apid;
	return true;
}

static void
usbtemp_spmi_unmap(struct usbtemp_spmi *bus)
{
	ace6_power_spmi_unmap(bus->writer, ARB_V7_WRITE_CHANNEL);
	ace6_power_spmi_unmap(bus->observer, ARB_V7_OBSERVER_SIZE);
	*bus = (struct usbtemp_spmi){ 0 };
}

static bool
usbtemp_prepare_pin(uint16_t ppid, uint8_t subtype)
{
	struct usbtemp_spmi pin = { 0 };
	uint8_t id[2] = { 0 }, config[ACE6_PMIC_GPIO_EN_CTL - ACE6_PMIC_GPIO_MODE_CTL + 1] = { 0 };
	bool ready = usbtemp_spmi_map(&pin, ppid) &&
	    usbtemp_spmi_read(&pin, ACE6_PMIC_GPIO_TYPE, id, sizeof(id)) &&
	    id[0] == ACE6_PMIC_GPIO_TYPE_GPIO && id[1] == subtype &&
	    usbtemp_spmi_read(&pin, ACE6_PMIC_GPIO_MODE_CTL, config, sizeof(config));
	if (ready && !ace6_pmic_gpio_ntc_matches(config)) {
		ready = pin.writer != 0;
		for (unsigned i = 0; ready && i < sizeof(ace6_pmic_gpio_ntc_state) /
		    sizeof(ace6_pmic_gpio_ntc_state[0]); i++) {
			const struct ace6_pmic_gpio_write *entry = &ace6_pmic_gpio_ntc_state[i];
			ready = usbtemp_spmi_write(&pin, entry->reg, &entry->value, 1);
		}
		ready = ready && usbtemp_spmi_read(&pin, ACE6_PMIC_GPIO_MODE_CTL, config, sizeof(config)) &&
		    ace6_pmic_gpio_ntc_matches(config);
	}
	hakios_tl("ace6-usbtemp: NTC GPIO PPID=%#x APID=%u writable=%d id=%#x/%#x mode=%#x pull=%#x in=%#x source=%#x enable=%#x ready=%d\n",
	    ppid, pin.apid, pin.writer != 0, id[0], id[1], config[0], config[2], config[3], config[4], config[6], ready);
	usbtemp_spmi_unmap(&pin);
	return ready;
}

static bool
usbtemp_check_gpio04(void)
{
	struct usbtemp_spmi pin = { 0 };
	uint8_t id[2] = { 0 }, config[7] = { 0 };
	const bool ready = usbtemp_spmi_map(&pin, PM8550_GPIO04_PPID) &&
	    usbtemp_spmi_read(&pin, ACE6_PMIC_GPIO_TYPE, id, sizeof(id)) &&
	    usbtemp_spmi_read(&pin, ACE6_PMIC_GPIO_MODE_CTL, config, sizeof(config)) &&
	    ace6_board_thermals_gpio04_ready(id, config);
	usbtemp_spmi_unmap(&pin);
	if (!ready)
		hakios_tl("ace6-usbtemp: PM8550 GPIO4 ADC state unavailable id=%#x/%#x mode=%#x pull=%#x in=%#x source=%#x enable=%#x\n",
		    id[0], id[1], config[0], config[2], config[3], config[4], config[6]);
	return ready;
}

static void
usbtemp_log_adc_failure(enum ace6_adc_result result, unsigned irq, unsigned irq_delta)
{
	static const char *const stages[] = {
		[ACE6_ADC_WAIT_READY] = "mailbox-ready",
		[ACE6_ADC_WAIT_DISABLE] = "slot-disable",
		[ACE6_ADC_WAIT_DRAIN] = "stale-status-ack",
		[ACE6_ADC_WAIT_EOC] = "conversion-eoc",
		[ACE6_ADC_WAIT_ACK] = "result-status-ack",
	};
	uint8_t config[7], hs_status[2], eoc, errors, request;
	if (usbtemp_spmi_read(&sdam, ACE6_ADC_SID, config, sizeof(config))) {
		hakios_tl("ace6-usbtemp: ADC5 config sid=%#x slot=%#x timer=%#x dig=%#x avg=%#x channel=%#x settle=%#x\n",
		    config[0], config[1], config[2], config[3], config[4], config[5], config[6]);
	}
	if (result == ACE6_ADC_TIMEOUT &&
	    usbtemp_spmi_read(&sdam, ACE6_ADC_HS, hs_status, sizeof(hs_status)) &&
	    usbtemp_spmi_read(&sdam, ACE6_ADC_EOC, &eoc, 1) &&
	    usbtemp_spmi_read(&sdam, ACE6_ADC_ERRORS, &errors, 1) &&
	    usbtemp_spmi_read(&sdam, ACE6_ADC_REQUEST, &request, 1)) {
		uint8_t irq_regs[9];
		hakios_tl("ace6-usbtemp: ADC5 timeout stage=%s hs=%#x status=%#x eoc=%#x errors=%#x request=%#x irq=%u delta=%u masked=%d\n",
		    stages[adc.wait_stage],
		    hs_status[0], hs_status[1], eoc, errors, request,
		    irq, irq_delta, usbtemp_irq_masked());
		if (usbtemp_spmi_read(&sdam, 0x10, irq_regs, 8) &&
		    usbtemp_spmi_read(&sdam, 0x18, &irq_regs[8], 1)) {
			hakios_tl("ace6-usbtemp: SDAM0 IRQ rt=%#x type=%#x pol=%#x/%#x enabled=%#x latched=%#x pending=%#x\n",
			    irq_regs[0], irq_regs[1], irq_regs[2], irq_regs[3], irq_regs[5], irq_regs[7], irq_regs[8]);
		}
	}
}

static void
usbtemp_schedule(unsigned delay_ms)
{
	if (delay_ms) {
		uint64_t deadline;
		clock_interval_to_deadline(delay_ms, NSEC_PER_MSEC, &deadline);
		thread_call_enter_delayed_with_leeway(sampler, (void *)generation, deadline, 0,
		    delay_ms == ACE6_USBTEMP_CONFIRM_MS ? THREAD_CALL_DELAY_SYS_CRITICAL : THREAD_CALL_DELAY_SYS_NORMAL);
	} else {
		thread_call_enter1(sampler, (void *)generation);
	}
}

static struct ace6_ufcs_btb_sample
usbtemp_read_btb(uint64_t started_at)
{
	static const uint16_t channels[] = { ACE6_ADC_BATT_BTB, ACE6_ADC_USB_BTB, ACE6_ADC_MOS_BTB };
	struct ace6_ufcs_btb_sample next = { .started_ms = started_at / 1000 };
	int32_t *const readings[] = { &next.battery_mc, &next.usb_mc, &next.mos_mc };
	adc.deadline_us = started_at + ACE6_USBTEMP_MONITOR_MS * 1000;
	bool complete = true;
	for (unsigned i = 0; i < sizeof(channels); i++) {
		uint16_t raw;
		if (ace6_adc_read_code(&adc, channels[i], &raw) != ACE6_ADC_OK ||
		    !ace6_adc5_therm_processed(raw, ACE6_ADC5_GEN4_FULL_SCALE, readings[i])) {
			complete = false;
			break;
		}
	}
	const uint64_t now = usbtemp_now_us();
	next.sampled_ms = now / 1000;
	next.valid = complete && now < adc.deadline_us;
	adc.deadline_us = 0;
	return next;
}

static void
usbtemp_sample(thread_call_param_t first __unused, thread_call_param_t tag)
{
	lck_mtx_lock(&usbtemp_lock);
	bool current = active && (uintptr_t)tag == generation;
	lck_mtx_unlock(&usbtemp_lock);
	if (!current) return;

	struct ace6_ntc pair[2] = { 0 };
	uint16_t left = 0, right = 0;
	const uint64_t started_at = usbtemp_now_us();
	uint16_t input = ACE6_ADC_LEFT;
	unsigned irq_at_start = usbtemp_irq_sequence();
	enum ace6_adc_result result = ace6_adc_read_code(&adc, input, &left);
	if (result == ACE6_ADC_OK) {
		input = ACE6_ADC_RIGHT;
		irq_at_start = usbtemp_irq_sequence();
		result = ace6_adc_read_code(&adc, input, &right);
	}
	const unsigned irq_at_end = usbtemp_irq_sequence();
	if (result == ACE6_ADC_OK &&
	    (!ace6_ntc_decode(left, &pair[0]) || !ace6_ntc_decode(right, &pair[1])))
		result = ACE6_ADC_INVALID;
	const uint64_t now = usbtemp_now_us();
	struct ace6_charge_gauge gauge = { 0 };
	bool gauge_valid = ace6_sn28_charge_snapshot(&gauge, now / 1000);

	bool read_btb = false, read_board = false;
	const uint64_t board_deadline = started_at + ACE6_USBTEMP_MONITOR_MS * 1000;
	lck_mtx_lock(&usbtemp_lock);
	if (active && (uintptr_t)tag == generation) {
		if (result != previous_result && result != ACE6_ADC_OK) {
			hakios_tl("ace6-usbtemp: ADC5 input=%#x result=%d slot_state=%d raw=%#x/%#x\n",
			    input, result, adc.slot_state, left, right);
			if (result == ACE6_ADC_TIMEOUT || result == ACE6_ADC_CONFIG_MISMATCH)
				usbtemp_log_adc_failure(result, irq_at_end, irq_at_end - irq_at_start);
		}
		if (previous_result != ACE6_ADC_OK && result == ACE6_ADC_OK)
			hakios_tl("ace6-usbtemp: ADC5 pair resumed raw=%#x/%#x\n", left, right);
		previous_result = result;
		valid = result == ACE6_ADC_OK && now - started_at < ACE6_USBTEMP_MONITOR_MS * 1000;
		const int16_t ntc[] = { pair[0].celsius, pair[1].celsius };
		if (valid) {
			sample[0] = pair[0];
			sample[1] = pair[1];
			sampled_at = now;
		}
		const unsigned delay = ace6_usbtemp_observe(&policy, now / 1000, ntc, valid,
		    gauge.temperature_centi, battery_present && gauge_valid);
		/* Connector confirmation and recovery always get the immediate slot. */
		if (!ace6_usbtemp_pair_safe(valid, ntc[0], ntc[1]) || policy.trip || policy.checking) {
			btb_sample.valid = false;
			board_thermals.valid = false;
		} else if (battery_present && delay == ACE6_USBTEMP_MONITOR_MS) {
			/* Start one connector interval early so a 500 ms consumer
			 * can see fresh data even when the two workers are out of phase. */
			read_btb = btb_enabled && (!btb_sample.started_ms || now / 1000 - btb_sample.started_ms >=
			    ACE6_UFCS_MONITOR_MS - ACE6_USBTEMP_MONITOR_MS);
			read_board = board_thermals_enabled && !read_btb && now >= board_thermals_due && now < board_deadline;
			if (read_board) board_thermals_due = now + ACE6_BOARD_THERMALS_INTERVAL_US;
		}
		if (delay && !read_btb && !read_board) usbtemp_schedule(delay);
	}
	lck_mtx_unlock(&usbtemp_lock);
	if (!read_btb && !read_board) return;

	/* The optional board read uses the remaining connector interval and
	 * never shares a round with a scheduled BTB read. */
	struct ace6_ufcs_btb_sample btb = { 0 };
	struct ace6_board_thermals board = { 0 };
	if (read_btb) btb = usbtemp_read_btb(now);
	else board = ace6_board_thermals_read(&adc, board_deadline);
	const uint64_t next_us = read_btb ? now + ACE6_USBTEMP_MONITOR_MS * 1000 : board_deadline;
	const uint64_t finished = usbtemp_now_us();
	lck_mtx_lock(&usbtemp_lock);
	if (active && (uintptr_t)tag == generation) {
		if (read_btb) btb_sample = btb;
		else board_thermals = board;
		usbtemp_schedule(finished < next_us ? (unsigned)((next_us - finished + 999) / 1000) : 0);
	}
	lck_mtx_unlock(&usbtemp_lock);
}

bool
ace6_usbtemp_start(bool ufcs)
{
	const struct hakios_board *board = hakios_board();
	if (!board || strcmp(board->name, "ace6") != 0) return false;
	const bool left = usbtemp_prepare_pin(PMIH010X_USB_TEMP_LEFT_PPID, ACE6_PMIC_GPIO_SUBTYPE_MV_VIN3);
	const bool right = usbtemp_prepare_pin(PMIH010X_USB_TEMP_RIGHT_PPID, ACE6_PMIC_GPIO_SUBTYPE_LV_VIN2);
	if (left && right && usbtemp_spmi_map(&sdam, SDAM0_PPID) && sdam.writer) {
		/* The stock monitor runs in a normal kernel thread. A throttled
		 * callout can miss the 50 ms sampling interval and ADC wakeups. */
		sampler = thread_call_allocate_with_options(usbtemp_sample, NULL,
		    THREAD_CALL_PRIORITY_KERNEL, THREAD_CALL_OPTIONS_ONCE);
	}
	if (!sampler) {
		ace6_usbtemp_stop();
		return false;
	}
	btb_enabled = ufcs && usbtemp_prepare_pin(PMIH010X_MOS_BTB_PPID, ACE6_PMIC_GPIO_SUBTYPE_LV_VIN2);
	board_thermals_enabled = ufcs && usbtemp_check_gpio04();
	const bool interrupt = usbtemp_irq_start();
	if (!interrupt) usbtemp_irq_stop();
	hakios_tl("ace6-usbtemp: PMK8550 SDAM0 APID=%u completion=%s\n", sdam.apid,
	    interrupt ? "SPMI/PDC with slot polling" : "slot polling");
	return true;
}

void
ace6_usbtemp_monitor(bool present)
{
	lck_mtx_lock(&usbtemp_lock);
	battery_present = present;
	if (sampler && !active) {
		active = true;
		if (!policy.trip) usbtemp_schedule(0);
		else if (policy.recovery == ACE6_USBTEMP_RECOVERY_CHECKING ||
		    policy.recovery == ACE6_USBTEMP_RECOVERY_COOL) usbtemp_schedule(ACE6_USBTEMP_RECOVERY_MS);
	}
	lck_mtx_unlock(&usbtemp_lock);
}

static void
usbtemp_invalidate_locked(void)
{
	generation++;
	valid = false;
	btb_sample = (struct ace6_ufcs_btb_sample){ 0 };
	board_thermals = (struct ace6_board_thermals){ 0 };
	board_thermals_due = 0;
	active = false;
	battery_present = false;
	previous_result = ACE6_ADC_OK;
	ace6_usbtemp_clear_history(&policy);
	if (sampler) thread_call_cancel(sampler);
}

void
ace6_usbtemp_invalidate(void)
{
	lck_mtx_lock(&usbtemp_lock);
	/* CC disable removes the input and generates an unplug notification.
	 * Keep the stock thermal recovery sampler alive across that event. The
	 * stop path separately drains it before releasing the ADC resources. */
	if (active && !policy.trip) usbtemp_invalidate_locked();
	lck_mtx_unlock(&usbtemp_lock);
}

struct ace6_usbtemp_status
ace6_usbtemp_snapshot(void)
{
	lck_mtx_lock(&usbtemp_lock);
	const unsigned max_age_ms = policy.trip ? 2 * ACE6_USBTEMP_RECOVERY_MS : 2 * ACE6_USBTEMP_MONITOR_MS;
	struct ace6_usbtemp_status status = {
		.fresh = ace6_usbtemp_pair_safe(valid, sample[0].celsius, sample[1].celsius) &&
		    usbtemp_now_us() - sampled_at < max_age_ms * 1000,
		.trip = policy.trip, .checking = policy.checking,
		.recovery = policy.recovery, .cooldown = policy.cooldown,
	};
	if (status.fresh) {
		status.left = sample[0];
		status.right = sample[1];
	}
	lck_mtx_unlock(&usbtemp_lock);
	return status;
}

struct ace6_ufcs_btb_sample
ace6_usbtemp_btb_snapshot(void)
{
	lck_mtx_lock(&usbtemp_lock);
	struct ace6_ufcs_btb_sample snapshot = btb_sample;
	snapshot.valid = ace6_ufcs_btb_fresh(&snapshot, usbtemp_now_us() / 1000);
	lck_mtx_unlock(&usbtemp_lock);
	return snapshot;
}

struct ace6_board_thermals
ace6_usbtemp_board_snapshot(void)
{
	lck_mtx_lock(&usbtemp_lock);
	struct ace6_board_thermals snapshot = board_thermals;
	if (!battery_present || !ace6_board_thermals_fresh(&snapshot, usbtemp_now_us()))
		snapshot = (struct ace6_board_thermals){ 0 };
	lck_mtx_unlock(&usbtemp_lock);
	return snapshot;
}

/* Called after GPIO-low verification and ACK of the stock Type-C recovery
 * SET. The next qualification round rechecks attachment before input resume. */
bool
ace6_usbtemp_finish_recovery(void)
{
	lck_mtx_lock(&usbtemp_lock);
	bool recovered = policy.trip && policy.recovery == ACE6_USBTEMP_RECOVERY_COOL &&
	    valid && usbtemp_now_us() - sampled_at < 2 * ACE6_USBTEMP_RECOVERY_MS * 1000 &&
	    ace6_usbtemp_pair_safe(true, sample[0].celsius, sample[1].celsius) &&
	    sample[0].celsius < 55 && sample[1].celsius < 55;
	if (recovered) {
		policy = (struct ace6_usbtemp_policy){ 0 };
		usbtemp_schedule(0);
	}
	lck_mtx_unlock(&usbtemp_lock);
	return recovered;
}

void
ace6_usbtemp_stop(void)
{
	lck_mtx_lock(&usbtemp_lock);
	usbtemp_invalidate_locked();
	thread_call_t call = sampler;
	sampler = NULL;
	lck_mtx_unlock(&usbtemp_lock);
	if (call) {
		thread_call_cancel_wait(call);
		thread_call_free(call);
	}
	if (adc.slot_state != ACE6_ADC_SLOT_IDLE && sdam.writer) {
		enum ace6_adc_result result = adc.slot_state == ACE6_ADC_SLOT_CLEARING ?
		    ace6_adc_prepare_slot(&adc) : ace6_adc_disable_slot(&adc);
		if (result != ACE6_ADC_OK)
			hakios_tl("ace6-usbtemp: slot 0 cleanup failed result=%u state=%u\n", result, adc.slot_state);
	}
	if (adc_irq.attached)
		hakios_tl("ace6-usbtemp: SDAM0 delivered=%u masked=%u\n",
		    __atomic_load_n(&adc_irq.delivered, __ATOMIC_RELAXED), __atomic_load_n(&adc_irq.masked, __ATOMIC_RELAXED));
	usbtemp_irq_stop();
	usbtemp_spmi_unmap(&sdam);
}
