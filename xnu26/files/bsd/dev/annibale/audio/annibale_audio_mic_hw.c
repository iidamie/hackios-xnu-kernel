/* PLQ110 WCD939x handset input, following the stock DT and OnePlus codec,
 * SoundWire and LPASS CDC sequences. Resources belong to one capture session. */
#include <kern/clock.h>
#include <libkern/libkern.h>
#include <sys/annibale_rpmh.h>
#include <vm/memory_types.h>
#include "ace6_audio.h"
#include "Ace6AudioPrm.h"
#include "PLQ110MicRoute.h"

extern void hakios_tl(const char *, ...) __printflike(1, 2);
extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned);
extern void ml_io_unmap(vm_offset_t, vm_size_t);
#define say(...) hakios_tl("ace6-mic: " __VA_ARGS__)

enum mic_window { MIC_VA, MIC_TX, MIC_LPI, MIC_SWR, MIC_RESET, MIC_WINDOWS };
static struct mic_window_map {
	vm_offset_t pa;
	vm_size_t bytes;
	vm_offset_t va;
} mic_maps[MIC_WINDOWS] = {
	[MIC_VA] = { 0x07660000, 0x4000 },
	[MIC_TX] = { 0x06ae0000, 0x4000 },
	[MIC_LPI] = { 0x07760000, 0x10000 },
	[MIC_SWR] = { 0x07630000, 0x8000 },
	[MIC_RESET] = { 0x0f164000, 0x4000 }, /* GPIO101 at offset 0x1000 */
};

static struct mic_saved_register {
	uint32_t previous, mask;
	uint16_t offset;
	enum mic_window window;
} mic_saved[64];
static unsigned mic_saved_count;
static unsigned mic_prm_owned;
static bool mic_bias_rail_requested;
static bool mic_ref_rail_ready;
static bool mic_reset_driven;

static const struct ace6_prm_resource mic_prm[] = {
	/* PLQ110 audio_prm_set_vote_against_sleep() uses the newer vote ABI. */
	{ .parameter = ACE6_PRM_LPASS_AWAKE, .id = 1 },
	{ .parameter = ACE6_PRM_HW_CORE, .id = 2 }, /* digital codec power */
	/* The vendor clock manager shares TX_CORE_CLK with VA during record.
	 * PRM clock 0x307 belongs to the separate VA-only route. */
	{ .parameter = ACE6_PRM_HW_CLOCK, .id = 0x30c, .rate = 19200000 },
};

static uint32_t
mic_read(enum mic_window window, uint16_t reg)
{
	return *(volatile uint32_t *)(mic_maps[window].va + reg);
}

static void
mic_write(enum mic_window window, uint16_t reg, uint32_t value)
{
	*(volatile uint32_t *)(mic_maps[window].va + reg) = value;
	__builtin_arm_dsb(0xf);
}

static bool
mic_save(enum mic_window window, uint16_t reg, uint32_t mask, uint32_t current)
{
	unsigned i;
	for (i = 0; i < mic_saved_count; i++) {
		if (mic_saved[i].window == window && mic_saved[i].offset == reg) break;
	}
	if (i == mic_saved_count) {
		if (i == sizeof(mic_saved) / sizeof(mic_saved[0])) return false;
		mic_saved[i] = (struct mic_saved_register){ .window = window, .offset = reg };
		mic_saved_count++;
	}
	struct mic_saved_register *saved = &mic_saved[i];
	saved->previous |= current & (mask & ~saved->mask);
	saved->mask |= mask;
	return true;
}

static bool
mic_update(enum mic_window window, uint16_t reg, uint32_t mask, uint32_t value)
{
	uint32_t current = mic_read(window, reg);
	if (!mic_save(window, reg, mask, current)) return false;
	uint32_t next = (current & ~mask) | (value & mask);
	if (current != next) mic_write(window, reg, next);
	if ((mic_read(window, reg) & mask) == (value & mask)) return true;
	say("register window=%u offset=%#x rejected %#x (mask %#x)\n", window, reg, value, mask);
	return false;
}

static bool
mic_restore_registers(void)
{
	while (mic_saved_count) {
		const struct mic_saved_register *reg = &mic_saved[mic_saved_count - 1];
		uint32_t current = mic_read(reg->window, reg->offset);
		mic_write(reg->window, reg->offset, (current & ~reg->mask) | reg->previous);
		if ((mic_read(reg->window, reg->offset) & reg->mask) != reg->previous) return false;
		mic_saved_count--;
	}
	return true;
}

#include "annibale_audio_mic_swr.inc"
#include "annibale_audio_mic_wcd.inc"

static bool
mic_clocks(bool acquire)
{
	unsigned count = sizeof(mic_prm) / sizeof(mic_prm[0]);
	for (unsigned step = 0; step < count; step++) {
		unsigned i = acquire ? step : count - 1 - step;
		unsigned bit = 1u << i;
		if (!acquire && !(mic_prm_owned & bit)) continue;
		enum ace6_audio_prm_result result = ace6_audio_capture_prm(&mic_prm[i], acquire);
		if (acquire && result != ACE6_AUDIO_PRM_REJECTED) mic_prm_owned |= bit;
		if (result != ACE6_AUDIO_PRM_APPLIED) {
			say("LPASS parameter %#x resource %#x %s result=%u\n", mic_prm[i].parameter,
			    mic_prm[i].id, acquire ? "acquire" : "release", result);
			return false;
		}
		if (!acquire) mic_prm_owned &= ~bit;
	}
	return true;
}

static bool
mic_map_windows(void)
{
	for (unsigned i = 0; i < MIC_WINDOWS; i++) {
		mic_maps[i].va = ml_io_map_unmappable(mic_maps[i].pa, mic_maps[i].bytes, VM_WIMG_IO);
		if (!mic_maps[i].va) return false;
	}
	return true;
}

static bool
mic_va_start(void)
{
	if (mic_read(MIC_VA, 0x0008) & 1) {
		say("VA SoundWire clock already active\n");
		return false;
	}
	static const struct { uint8_t pin; uint16_t config; } pads[] = {
		{ 0, 0xc05 }, { 1, 0xc06 }, { 2, 0xc06 }, { 14, 0xc06 },
	};
	for (unsigned i = 0; i < sizeof(pads) / sizeof(pads[0]); i++) {
		/* Match the stock active pad state before enabling the bus clock.
		 * The value register's input sense bit is read-only. */
		unsigned pad = pads[i].pin * 0x1000;
		if (!mic_update(MIC_LPI, pad + 4, 2, 0) ||
		    !mic_update(MIC_LPI, pad, 0xfff, pads[i].config)) return false;
	}
	/* qcom,fs-gen-sequence and VA's SWR_CONTROL reset, gate, release. */
	if (!mic_update(MIC_VA, 0x0000, 1, 1) || !mic_update(MIC_VA, 0x0004, 3, 3) ||
	    !mic_update(MIC_VA, 0x0004, 3, 1) || !mic_update(MIC_VA, 0x0080, 2, 2)) return false;
	/* The PLQ110 VA regcache replays the SWR microphone controls from
	 * va_macro_init after FS setup and before releasing the bus clock. */
	for (uint16_t ctl = 0x00d0; ctl <= 0x00d8; ctl += 4) {
		if (!mic_update(MIC_VA, ctl, 0xee, 0xcc)) return false;
	}
	return mic_update(MIC_VA, 0x0008, 3, 2) && mic_update(MIC_VA, 0x0008, 3, 3) &&
	    mic_update(MIC_VA, 0x0008, 3, 1);
}

enum {
	TX_PATH_CTL = 0x00, TX_PATH_CFG0 = 0x04, TX_VOL_CTL = 0x0c, TX_PATH_SEC2 = 0x18,
	TX0_PATH_SEC7 = 0x042c,
	TX_FS_MASK = 0x0f, TX_FS_48KHZ = 4, TX_MUTE = 0x10, TX_CLK_EN = 0x20, TX_RESET = 0x40,
	TX_HPF_MASK = 0x60, TX_HPF_150HZ = 0x40,
	TX_AMIC_HPF_SETTLE_MS = 300, TX_UNMUTE_DELAY_MS = 10,
};

static struct mic_decimator {
	uint64_t hpf_deadline;
	uint32_t hpf_cutoff;
	bool enabled;
} mic_decs[PLQ110_MIC_CHANNELS];
static uint64_t mic_unmute_deadline;

static uint16_t
mic_dec_path(unsigned channel)
{
	return 0x400 + 0x80 * plq110_handset_mic[channel].decimator;
}

static bool
mic_decs_prepare(void)
{
	for (unsigned i = 0; i < PLQ110_MIC_CHANNELS; i++) {
		const struct plq110_mic_channel *route = &plq110_handset_mic[i];
		unsigned mux = 0x100 + 8 * route->decimator;
		uint16_t path = mic_dec_path(i);
		if (mic_read(MIC_TX, path + TX_PATH_CTL) & (TX_CLK_EN | TX_RESET)) return false;
		if (!mic_update(MIC_TX, path + TX_PATH_CTL, TX_FS_MASK | TX_MUTE, TX_FS_48KHZ | TX_MUTE) ||
		    !mic_update(MIC_TX, mux, 0x0f, route->smic_mux) || !mic_update(MIC_TX, mux + 4, 3, 1) ||
		    !mic_update(MIC_TX, path + TX_PATH_CFG0, 0x06, 0)) return false; /* ADC_DEFAULT */
	}
	return true;
}

static bool
mic_decs_start(void)
{
	for (unsigned i = 0; i < PLQ110_MIC_CHANNELS; i++) {
		struct mic_decimator *dec = &mic_decs[i];
		uint16_t path = mic_dec_path(i);
		if (!mic_update(MIC_TX, path + TX_PATH_CTL, TX_CLK_EN, TX_CLK_EN)) return false;
		dec->enabled = true;
		dec->hpf_cutoff = mic_read(MIC_TX, path + TX_PATH_CFG0) & TX_HPF_MASK;
		if (dec->hpf_cutoff != TX_HPF_150HZ) {
			/* OnePlus TX macro POST_PMU uses 150 Hz while the analog input settles. */
			clock_interval_to_deadline(TX_AMIC_HPF_SETTLE_MS, NSEC_PER_MSEC, &dec->hpf_deadline);
			if (!mic_update(MIC_TX, path + TX_PATH_CFG0, TX_HPF_MASK, TX_HPF_150HZ) ||
			    !mic_update(MIC_TX, path + TX_PATH_SEC2, 3, 2) ||
			    !mic_update(MIC_TX, path + TX_PATH_SEC2, 3, 1)) return false;
			delay_for_interval(6, NSEC_PER_MSEC);
		}
		/* Latch the 0 dB handset gain after enabling this decimator, even if unchanged. */
		uint32_t gain = mic_read(MIC_TX, path + TX_VOL_CTL);
		if (!mic_save(MIC_TX, path + TX_VOL_CTL, 0xff, gain)) return false;
		mic_write(MIC_TX, path + TX_VOL_CTL, gain & ~0xffu);
		if (mic_read(MIC_TX, path + TX_VOL_CTL) & 0xff) return false;
	}
	return true;
}

static bool
mic_dec_restore_hpf(unsigned channel, uint32_t gate_us)
{
	struct mic_decimator *dec = &mic_decs[channel];
	uint16_t path = mic_dec_path(channel);
	if (!mic_update(MIC_TX, path + TX_PATH_CFG0, TX_HPF_MASK, dec->hpf_cutoff) ||
	    !mic_update(MIC_TX, path + TX_PATH_SEC2, 3, 2)) return false;
	delay_for_interval(gate_us, NSEC_PER_USEC);
	if (!mic_update(MIC_TX, path + TX_PATH_SEC2, 3, 1)) return false;
	dec->hpf_deadline = 0;
	return true;
}

static bool
mic_poll_input(void)
{
	uint64_t now = mach_absolute_time();
	if (mic_unmute_deadline && now >= mic_unmute_deadline) {
		for (unsigned i = 0; i < PLQ110_MIC_CHANNELS; i++) {
			if (!mic_update(MIC_TX, mic_dec_path(i) + TX_PATH_CTL, TX_MUTE, 0)) return false;
		}
		mic_unmute_deadline = 0;
	}
	for (unsigned i = 0; i < PLQ110_MIC_CHANNELS; i++) {
		if (mic_decs[i].hpf_deadline && now >= mic_decs[i].hpf_deadline &&
		    !mic_dec_restore_hpf(i, 20)) return false; /* Stock 48 kHz gate interval. */
	}
	return true;
}

static bool
mic_decs_stop(void)
{
	mic_unmute_deadline = 0;
	for (unsigned i = 0; i < PLQ110_MIC_CHANNELS; i++) {
		if (mic_decs[i].enabled && !mic_update(MIC_TX, mic_dec_path(i) + TX_PATH_CTL, TX_MUTE, TX_MUTE)) return false;
	}
	for (unsigned i = 0; i < PLQ110_MIC_CHANNELS; i++) {
		struct mic_decimator *dec = &mic_decs[i];
		if (!dec->enabled) continue;
		uint16_t ctl = mic_dec_path(i) + TX_PATH_CTL;
		/* Cancel the analog HPF settling step before removing the clock. The
		 * PRE_PMD path uses a longer gate interval than the running path. */
		if ((dec->hpf_deadline && !mic_dec_restore_hpf(i, 1000)) ||
		    !mic_update(MIC_TX, ctl, TX_CLK_EN, 0) ||
		    !mic_update(MIC_TX, ctl, TX_RESET, TX_RESET) ||
		    !mic_update(MIC_TX, ctl, TX_RESET, 0)) return false;
		dec->enabled = false;
	}
	return true;
}

static bool
mic_prepare_input(void)
{
	/* Playback initialization already acquired the shared 1.8 V ldob15.
	 * The ref-clock supply also powers UFS. Its APPS vote belongs to the
	 * board lifetime and cannot be withdrawn on recorder close. */
	if (!mic_ref_rail_ready) {
		mic_ref_rail_ready = annibale_rpmh_regulator("ldoi2", 1200, true, ANNIBALE_RPMH_MODE_NONE);
		if (!mic_ref_rail_ready) return false;
	}
	mic_bias_rail_requested = true;
	if (!annibale_rpmh_regulator("bobb1", 3296, true, ANNIBALE_RPMH_MODE_NONE) || !mic_clocks(true) ||
	    !mic_map_windows()) {
		say("cannot acquire WCD939x supplies or LPASS resources\n");
		return false;
	}
	if (!mic_va_start()) return false;
	if (mic_read(MIC_SWR, SWR_COMP_CFG) & 1) {
		say("VA SoundWire master already active\n");
		return false;
	}
	/* GPIO101, output, function 0, 6 mA. Stock delay is 80 us per edge. */
	if (!mic_update(MIC_RESET, 0x1004, 2, 0) || !mic_update(MIC_RESET, 0x1000, 0x3ff, 0x240)) return false;
	mic_reset_driven = true;
	delay_for_interval(80, NSEC_PER_USEC);
	if (!mic_update(MIC_RESET, 0x1004, 2, 2)) return false;
	delay_for_interval(80, NSEC_PER_USEC);
	if (!swr_start()) {
		say("cannot start the VA SoundWire input bus\n");
		return false;
	}
	/* Keep TX clocks available while restoring the decimators, even though
	 * GRAPH_START precedes enabling them. Restoration walks in reverse. */
	if (!mic_save(MIC_TX, 0, 1, mic_read(MIC_TX, 0)) ||
	    !mic_save(MIC_TX, 4, 1, mic_read(MIC_TX, 4))) return false;
	if (!wcd_prepare_route() || !mic_decs_prepare()) {
		say("cannot prepare WCD939x ADC1/ADC4 or TX decimator muxes\n");
		return false;
	}
	return true;
}

static bool
mic_start_input(void)
{
	/* The stock route enables TX MCLK and the decimators after GRAPH_START. */
	/* tx_macro_init overrides the DEC0 SEC7 reset value. The stock TX
	 * regcache applies it before enabling TX MCLK and its frame counter. */
	if (!mic_update(MIC_TX, TX0_PATH_SEC7, 0x3f, 0x0a) ||
	    !mic_update(MIC_TX, 0x0000, 1, 1) || !mic_update(MIC_TX, 0x0004, 1, 1) ||
	    !wcd_enable_bias() || !mic_decs_start() || !wcd_start_adc()) {
		say("cannot start WCD939x ADC1/ADC4 or TX decimators\n");
		return false;
	}
	/* The stock DAI unmutes asynchronously after starting the analog route. */
	clock_interval_to_deadline(TX_UNMUTE_DELAY_MS, NSEC_PER_MSEC, &mic_unmute_deadline);
	say("WCD939x TX slave %u, ADC1/ADC4 routed to RXTX TX_3\n", swr_slave);
	return true;
}

static bool
mic_disable_input(void)
{
	if (!mic_decs_stop()) return false;
	if (swr_ports_changed && !swr_set_ports(false)) return false;
	if (wcd_saved_count && !wcd_restore()) return false;
	if (!swr_stop()) return false;
	if (mic_reset_driven) {
		if (!mic_update(MIC_RESET, 0x1004, 2, 0)) return false;
		mic_reset_driven = false;
	}
	if (!mic_restore_registers()) return false;
	for (unsigned i = 0; i < MIC_WINDOWS; i++) {
		if (!mic_maps[i].va) continue;
		ml_io_unmap(mic_maps[i].va, mic_maps[i].bytes);
		mic_maps[i].va = 0;
	}
	if (!mic_clocks(false)) return false;
	if (mic_bias_rail_requested) {
		if (!annibale_rpmh_regulator("bobb1", 0, false, ANNIBALE_RPMH_MODE_NONE)) return false;
		mic_bias_rail_requested = false;
	}
	return true;
}

const struct ace6_mic_input ace6_plq110_mic = {
	.prepare = mic_prepare_input, .start = mic_start_input,
	.poll = mic_poll_input, .disable = mic_disable_input,
};
