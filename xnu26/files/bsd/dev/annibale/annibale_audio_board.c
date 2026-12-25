/* SPDX-License-Identifier: MIT */
/* PLQ110 ADSP lifetime for Direct Metal. The PAS sequence is shared with V59. */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/annibale_rpmh.h>
#include <sys/annibale_scm.h>
#include <sys/systm.h>
#include <sys/param.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include "ace6_audio.h"
#include "board.h"

extern void hakios_tl(const char *format, ...) __printflike(1, 2);
extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned);
extern void ml_io_unmap(vm_offset_t, vm_size_t);
extern uint64_t kvtophys(vm_offset_t);
extern const uint8_t *annibale_image_file(const char *, const char *, uint64_t *, int *);
extern kern_return_t thread_terminate(thread_t);

#define ACE6_ADSP_RUNTIME
#include "AdspFirmwareLayout.h"
#include "AdspFirmwareRead.h"
#include "AdspXnuDigest.h"
#include "AdspImagePlan.h"
#include "AdspMetadataWorkspace.h"
#include "AdspPasMetadata.h"
#include "AdspSmemRead.h"
#include "AdspPower.h"
#include "AdspQmp.h"
#include "AdspDtbAuth.h"
#include "AdspSmp2p.h"
#include "AdspMainBoot.h"

static vm_offset_t ag_mapping;
static void xu_fence(void) { __builtin_arm_dsb(0xf); }
static bool xu_io_allowed(void) { return true; }

static uint64_t xu_uptime_ms(void)
{
	uint64_t ns;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / NSEC_PER_MSEC;
}

static void speaker_wait(unsigned ms);

#include "XnuAdspMetadata.inc"
#include "XnuAdspDtb.inc"
#include "XnuAdspMain.inc"
#include "ArmSmmu4K.inc"
#include "ArmSmmu4KContext.inc"
#include "ace6_audio_dma.inc"

static _Atomic bool speaker_stop_requested;
static _Atomic bool speaker_worker_live;
static _Atomic bool speaker_return_safe = true;
static uint32_t speaker_wakeup;
static unsigned speaker_rails_requested;
static bool speaker_handover_seen;
static bool speaker_crypto_ready;
static bool speaker_sysmon_ready;

static bool speaker_shutdown_ack(void)
{
	/* PLQ110 remoteproc interrupt "shutdown-ack" uses SMP2P bit 7. */
	return av_sync(&ma_share_io, &ma_shared) && (ma_shared.state & (1u << 7));
}

static int speaker_stop_dsp(void *ctx)
{
	return speaker_sysmon_ready || ma_stop(ctx);
}

struct speaker_bcm {
	const char *name;
	uint8_t channels;
	uint8_t width;
	bool keepalive;
};

struct speaker_icc_path {
	const char *name;
	unsigned client;
	const struct speaker_bcm *bcms;
	unsigned count;
	bool requested;
};

/* PLQ110 routes from the Sun interconnect topology and the ADSP DT node. */
static const struct speaker_bcm speaker_rproc_bcms[] = {
	{ "MC0", 4, 4, true },
	{ "SH0", 4, 16, true },
	{ "LP0", 1, 16, false },
};
static const struct speaker_bcm speaker_crypto_bcms[] = {
	{ "MC0", 4, 4, true },
	{ "SH0", 4, 16, true },
	{ "SH1", 0, 0, false }, /* Enable mask. */
	{ "SN0", 1, 16, true },
	{ "SN3", 1, 16, false },
	{ "CE0", 1, 8, false },
};
static struct speaker_icc_path speaker_rproc = {
	.name = "rproc_ddr", .client = ANNIBALE_RPMH_CLIENT_ADSP,
	.bcms = speaker_rproc_bcms, .count = sizeof(speaker_rproc_bcms) / sizeof(speaker_rproc_bcms[0]),
};
static struct speaker_icc_path speaker_crypto = {
	.name = "crypto_ddr", .client = ANNIBALE_RPMH_CLIENT_ADSP_CRYPTO,
	.bcms = speaker_crypto_bcms, .count = sizeof(speaker_crypto_bcms) / sizeof(speaker_crypto_bcms[0]),
};

static bool speaker_icc_vote(struct speaker_icc_path *path, bool acquire)
{
	if (!acquire && !path->requested) return true;
	struct annibale_rpmh_bcm_vote votes[sizeof(speaker_crypto_bcms) / sizeof(speaker_crypto_bcms[0])];
	for (unsigned i = 0; i < path->count; i++) {
		const struct speaker_bcm *bcm = &path->bcms[i];
		votes[i] = (struct annibale_rpmh_bcm_vote){ .name = bcm->name, .keepalive = bcm->keepalive };
		if (acquire && bcm->width) {
			votes[i].x = annibale_rpmh_bcm_kbps(bcm->name, UINT32_MAX, bcm->width * bcm->channels);
			votes[i].y = annibale_rpmh_bcm_kbps(bcm->name, UINT32_MAX, bcm->width);
			if (!votes[i].x || !votes[i].y) {
				hakios_tl("ace6-speaker: missing %s bandwidth data for %s\n", path->name, bcm->name);
				return false;
			}
		} else if (acquire) {
			votes[i].y = 1;
		}
	}
	enum annibale_rpmh_bcm_result result = annibale_rpmh_bcm_batch(path->client, votes, path->count);
	if (result == ANNIBALE_RPMH_BCM_COMPLETED) path->requested = acquire;
	if (result == ANNIBALE_RPMH_BCM_UNCONFIRMED) path->requested = true;
	hakios_tl("ace6-speaker: %s %s status=%u\n", path->name, acquire ? "vote" : "release", result);
	return result == ANNIBALE_RPMH_BCM_COMPLETED;
}

static bool speaker_rail_vote(bool acquire)
{
	static const struct { const char *name; uint32_t level; } rails[] = {
		{ "xo.lvl", ANNIBALE_RPMPD_LEVEL_SVS },
		{ "lcx.lvl", ANNIBALE_RPMPD_LEVEL_TURBO },
		{ "lmx.lvl", ANNIBALE_RPMPD_LEVEL_TURBO },
	};
	bool complete = true;
	const unsigned count = sizeof(rails) / sizeof(rails[0]);
	for (unsigned step = 0; step < count; step++) {
		unsigned i = acquire ? step : count - 1 - step;
		unsigned bit = 1u << i;
		if (!acquire && !(speaker_rails_requested & bit)) continue;
		if (acquire) speaker_rails_requested |= bit;
		if (!annibale_rpmh_arc_request(ANNIBALE_RPMH_CLIENT_ADSP, rails[i].name, acquire ? rails[i].level : 0)) {
			hakios_tl("ace6-speaker: %s %s failed\n", rails[i].name, acquire ? "vote" : "release");
			complete = false;
			if (acquire) break;
		} else if (!acquire) {
			speaker_rails_requested &= ~bit;
		}
	}
	if (complete) hakios_tl("ace6-speaker: proxy rails %s complete\n", acquire ? "vote" : "release");
	return complete;
}

static int speaker_power_prepare(void *ctx)
{
	/* qcom_q6v5_prepare sets the load state before adsp_start enables proxy rails. */
	return speaker_icc_vote(&speaker_rproc, true) && ad_prepare(ctx) && speaker_rail_vote(true);
}

static bool speaker_release_proxy(void)
{
	bool rails_released = !speaker_rails_requested || speaker_rail_vote(false);
	bool bw_released = !speaker_rproc.requested || speaker_icc_vote(&speaker_rproc, false);
	return rails_released && bw_released;
}

static bool speaker_poll_state(void)
{
	if (!av_sync(&ma_share_io, &ma_shared)) return true;
	if (ma_shared.state & 1u) return false;
	/* PLQ110 SMP2P bit 2 signals that the DSP owns its operating votes. */
	if (!speaker_handover_seen && (ma_shared.state & (1u << 2))) {
		speaker_handover_seen = true;
		hakios_tl("ace6-speaker: power handover state=%x\n", ma_shared.state);
		(void)speaker_release_proxy();
	}
	return true;
}

static struct ap_reply speaker_pas_call(void *ctx, struct ap_request request)
{
	if ((request.function == 0x42000201 || request.function == 0x42000206) && !speaker_crypto_ready) {
		speaker_crypto_ready = speaker_icc_vote(&speaker_crypto, true);
		if (!speaker_crypto_ready) return (struct ap_reply){ .status = -1 };
	}
	if (request.function == 0x42000206) {
		hakios_tl("ace6-speaker: PAS shutdown begin id=%llx handover=%u state=%x\n",
		    (unsigned long long)request.first, speaker_handover_seen, ma_shared.state);
	}
	return am_smc(ctx, request);
}

static void speaker_wait(unsigned ms)
{
	assert_wait_timeout((event_t)&speaker_wakeup, THREAD_UNINT, ms, NSEC_PER_MSEC);
	thread_block(THREAD_CONTINUE_NULL);
}

/* Sample before polling so a doorbell between draining the ring and arming
 * the wait cannot leave incoming messages for the next timer interval. */
static void speaker_wait_for_rx(uint32_t seen, unsigned ms)
{
	assert_wait_timeout((event_t)&speaker_wakeup, THREAD_UNINT, ms, NSEC_PER_MSEC);
	if (speaker_stop_requested || __atomic_load_n(&speaker_wakeup, __ATOMIC_ACQUIRE) != seen) {
		clear_wait(current_thread(), THREAD_AWAKENED);
	} else {
		thread_block(THREAD_CONTINUE_NULL);
	}
}

static bool speaker_glink_start(void)
{
	uint64_t end = xu_uptime_ms() + 5000;
	while (!speaker_stop_requested && xu_uptime_ms() < end) {
		if (!speaker_poll_state()) return false;
		struct ag_io read = { &ma_share_io, av_read, 0x200000, 0 };
		struct ag_result shared;
		ag_probe(&read, &shared);
		if (shared.queue_valid) {
			const struct ag_item *desc = &shared.item[2], *tx = &shared.item[3], *rx = &shared.item[4];
			return ace6_adsp_glink_open(ag_mapping, ad_maps[3].va, desc->offset,
			    tx->offset, tx->size, rx->offset, rx->size);
		}
		speaker_wait(5);
	}
	return false;
}

static int speaker_run(void *ctx)
{
	/* The mailbox transaction is complete. Wi-Fi may use QMP during playback. */
	if (ad_aop_locked) {
		lck_mtx_unlock(&hakios_aop_mailbox_lock);
		ad_aop_locked = 0;
	}
	if (!ma_ready(ctx)) return 0;
	speaker_crypto_ready = false;
	if (!speaker_icc_vote(&speaker_crypto, false)) return 1;
	if (!speaker_glink_start()) {
		hakios_tl("ace6-speaker: GLINK queue setup failed\n");
		return 1;
	}

	bool rx_irq = ace6_adsp_glink_watch(&speaker_wakeup);
	hakios_tl("ace6-speaker: GLINK RX uses %s\n", rx_irq ? "LPASS IPCC" : "timer polling");
	ace6_adsp_fastrpc_start();
	uint64_t end = xu_uptime_ms() + 5000;
	while (!speaker_stop_requested && !ace6_adsp_transport.ready() && xu_uptime_ms() < end) {
		uint32_t seen = __atomic_load_n(&speaker_wakeup, __ATOMIC_ACQUIRE);
		if (!speaker_poll_state() || !ace6_adsp_glink_poll()) break;
		speaker_wait_for_rx(seen, 5);
	}
	if (!speaker_stop_requested && ace6_adsp_transport.ready() &&
	    ace6_audio_playback_start(&ace6_adsp_transport, (void *)pcm_dma.memory, (UINT64_C(1) << 32) | pcm_dma.pa)) {
		hakios_tl("ace6-speaker: ADSP and GPR ready\n");
		ace6_motion_start();
		/* Publish the input with AudioReach. Opening it starts the hardware. */
		uint32_t mic_mode = 1;
		(void)PE_parse_boot_argn("ace6_mic", &mic_mode, sizeof(mic_mode));
		bool offer_mic = mic_mode == 1 || mic_mode == 2;
		uint64_t sample = 0;
		while (!speaker_stop_requested && ace6_audio_playback_alive()) {
			uint32_t seen = __atomic_load_n(&speaker_wakeup, __ATOMIC_ACQUIRE);
			if (!ace6_adsp_glink_poll()) break;
			if (offer_mic && ace6_audio_capture_ready()) {
				offer_mic = false;
				if (!ace6_audio_mic_publish(&ace6_plq110_mic)) hakios_tl("ace6-mic: device registration failed\n");
			}
			ace6_audio_mic_service();
			ace6_audio_capture_poll();
			ace6_motion_poll();
			uint64_t now = xu_uptime_ms();
			if (now >= sample) {
				if (!speaker_poll_state()) break;
				sample = now + 250;
			}
			speaker_wait_for_rx(seen, ace6_audio_playback_active() || ace6_audio_capture_active() ? 1 : 25);
		}
	} else {
		hakios_tl("ace6-speaker: GPR or amplifier initialization incomplete\n");
	}
	ace6_adsp_fastrpc_stop();
	ace6_motion_stop();
	ace6_audio_mic_remove();
	if (!speaker_stop_requested) pcm_dma_report_fault();

	if (!speaker_stop_requested) ace6_adsp_glink_abort();
	/* A slow graph command can finish in the feeder. Retain ownership until it exits. */
	while (!ace6_audio_playback_stop()) {
		ace6_adsp_glink_poll();
		speaker_wait(10);
	}
	ace6_audio_playback_close();
	ace6_audio_playback_release();
	if (speaker_stop_requested) speaker_sysmon_ready = ace6_adsp_sysmon_stop(speaker_shutdown_ack);
	return 1;
}

static void speaker_unmap_window(vm_offset_t va, vm_size_t size)
{
	vm_offset_t page = trunc_page(va);
	ml_io_unmap(page, round_page(va - page + size));
}

static bool speaker_prepare(void)
{
	uint64_t size = 0;
	hakios_tl("ace6-speaker: validating Boot firmware\n");
	int disk = -1;
	ad_source = annibale_image_file("fw", "ace6-adsp.bin", &size, &disk);
	hakios_tl("ace6-speaker: firmware lookup md%d bytes=%llu\n", disk, (unsigned long long)size);
	static const uint8_t expected[32] = ACE6_ADSP_FW_SHA256_BYTES;
	struct af_result firmware;
	af_validate(ad_source, size, expected, af_xnu_digest, &firmware);
	if (firmware.code) {
		hakios_tl("ace6-speaker: firmware validation failed (%u)\n", firmware.code);
		return false;
	}
	hakios_tl("ace6-speaker: firmware validated, segments available in %u files\n", firmware.files);
	ai_plan_make(ad_source, size, 0, &am_main);
	ai_plan_make(ad_source, size, 1, &am_dtb);
	if (am_main.code || am_dtb.code || am_main.metadata_bytes > AP_METADATA_SLOT ||
	    am_dtb.metadata_bytes > AP_METADATA_SLOT || am_main.memory_bytes != 0x5080000 ||
	    am_dtb.memory_bytes != 0x27000) return false;

	/* Firmware validation is independent of the power state of the Apps SMMU. */
	uint64_t end = xu_uptime_ms() + 30000;
	while (!speaker_stop_requested && !annibale_apps_smmu_ready() && xu_uptime_ms() < end) speaker_wait(50);
	if (speaker_stop_requested || !annibale_apps_smmu_ready()) return false;

	hakios_tl("ace6-speaker: mapping PLQ110 PAS and SMEM windows\n");
	for (unsigned i = 0; i < sizeof(ad_maps) / sizeof(ad_maps[0]); i++) {
		ad_maps[i].va = ml_io_map_unmappable(ad_maps[i].pa, ad_maps[i].size, VM_WIMG_IO);
		if (!ad_maps[i].va) return false;
	}
	/* SMEM and these reservations match the hardware-qualified cold-start probe. */
	ag_mapping = ml_io_map_unmappable(0x81d00000, 0x200000, VM_WIMG_WCOMB);
	ma_hwlock = ml_io_map_unmappable(0x1f43000, 0x1000, VM_WIMG_IO);
	am_mapping = ml_io_map_unmappable(AP_METADATA_BASE, AP_METADATA_BYTES, VM_WIMG_IO);
	ad_image = ml_io_map_unmappable(am_dtb.target, am_dtb.memory_bytes, VM_WIMG_IO);
	ma_main_image = ml_io_map_unmappable(am_main.target, am_main.memory_bytes, VM_WIMG_IO);
	if (!ag_mapping || !ma_hwlock || !am_mapping || !ad_image || !ma_main_image) return false;
	hakios_tl("ace6-speaker: PLQ110 windows mapped\n");
	/* Verify that GLINK describes an untouched APPS/ADSP cold partition before PAS. */
	struct ag_io read = { &ma_share_io, av_read, 0x200000, 0 };
	struct ag_result shared;
	ag_probe(&read, &shared);
	hakios_tl("ace6-speaker: cold SMEM layout code=%u mask=%x entries=%u\n",
	    shared.code, shared.mask, shared.entries);
	if (shared.code || shared.mask != 12 || shared.entries != 2) return false;
	if (!pcm_dma_start() || speaker_stop_requested) return false;

	volatile uint8_t *meta = (void *)am_mapping;
	for (unsigned i = 0; i < AP_METADATA_BYTES; i++) meta[i] = 0;
	for (unsigned i = 0; i < am_dtb.metadata_bytes; i++) meta[i] = ad_source[am_dtb.metadata + i];
	for (unsigned i = 0; i < am_main.metadata_bytes; i++) meta[AP_METADATA_SLOT + i] = ad_source[am_main.metadata + i];
	xu_fence();
	for (unsigned i = 0; i < AP_METADATA_BYTES; i++) {
		uint8_t expected_byte = 0;
		if (i < am_dtb.metadata_bytes) expected_byte = ad_source[am_dtb.metadata + i];
		if (i >= AP_METADATA_SLOT && i - AP_METADATA_SLOT < am_main.metadata_bytes) {
			expected_byte = ad_source[am_main.metadata + i - AP_METADATA_SLOT];
		}
		if (meta[i] != expected_byte) return false;
	}
	return true;
}

static void speaker_unmap(void)
{
	if (am_mapping) {
		volatile uint8_t *meta = (void *)am_mapping;
		for (unsigned i = 0; i < AP_METADATA_BYTES; i++) meta[i] = 0;
		xu_fence();
		speaker_unmap_window(am_mapping, AP_METADATA_BYTES);
	}
	if (ma_main_image) speaker_unmap_window(ma_main_image, am_main.memory_bytes);
	if (ad_image) speaker_unmap_window(ad_image, am_dtb.memory_bytes);
	if (ma_hwlock) speaker_unmap_window(ma_hwlock, 0x1000);
	if (ag_mapping) speaker_unmap_window(ag_mapping, 0x200000);
	for (unsigned i = 0; i < sizeof(ad_maps) / sizeof(ad_maps[0]); i++) {
		if (ad_maps[i].va) speaker_unmap_window(ad_maps[i].va, ad_maps[i].size);
	}
}

static int speaker_finish(void *ctx)
{
	ace6_adsp_glink_close();
	if (ad_qmp.on_sent && !ad_aop_locked) {
		lck_mtx_lock(&hakios_aop_mailbox_lock);
		ad_aop_locked = 1;
	}
	return ma_finish(ctx);
}

static void speaker_worker(__unused void *arg, __unused wait_result_t result)
{
	if (!speaker_stop_requested && speaker_prepare()) {
		am_auth_profile = am_main_profile = 1;
		struct ab_io io = { { NULL, speaker_pas_call }, NULL, speaker_power_prepare, ad_load, ma_load,
		    ma_allocate, speaker_run, speaker_stop_dsp, speaker_finish };
		ab_run(&io, &ma_state);
		am_auth_authorized = am_main_authorized = 0;
		if (ad_aop_locked) {
			lck_mtx_unlock(&hakios_aop_mailbox_lock);
			ad_aop_locked = 0;
		}
		if (ma_state.pinned || am_main_unsafe || (ad_qmp.on_sent && !ad_qmp.off_sent) ||
		    ad_qmp.pending || ad_qmp.link_owned || ad_qmp.channel_owned) {
			speaker_return_safe = false;
		}
	} else {
		hakios_tl("ace6-speaker: board preparation did not complete\n");
	}
	if (speaker_return_safe) {
		bool crypto_released = !speaker_crypto.requested || speaker_icc_vote(&speaker_crypto, false);
		bool proxy_released = speaker_release_proxy();
		bool dma_released = pcm_dma_release();
		bool fastrpc_released = fastrpc_dma_release();
		speaker_unmap();
		speaker_return_safe = crypto_released && proxy_released && dma_released && fastrpc_released;
	}
	hakios_tl("ace6-speaker: exit phase=%u code=%u ready=%u ack=%u PAS=%u/%u safe=%u\n",
	    ma_state.phase, ma_state.code, ma_state.ready, ma_state.stop_ack,
	    ma_state.main_shutdown, ma_state.dtb_shutdown, (unsigned)speaker_return_safe);
	speaker_worker_live = false;
	thread_wakeup((event_t)&speaker_wakeup);
	thread_terminate(current_thread());
}

void ace6_adsp_speaker_init(void)
{
	uint32_t enabled = 0;
	if (!hakios_board_has(HAKIOS_HAS_GPU_A830) || !hakios_board_has(HAKIOS_HAS_TOUCH_S3910) ||
	    !PE_parse_boot_argn("speaker", &enabled, sizeof(enabled)) || enabled != 1) return;
	if (speaker_stop_requested) return;
	speaker_worker_live = true;
	thread_t thread;
	if (kernel_thread_start(speaker_worker, NULL, &thread) == KERN_SUCCESS) {
		thread_set_thread_name(thread, "ace6-audio-adsp");
		thread_deallocate(thread);
	} else {
		speaker_worker_live = false;
	}
}

void ace6_adsp_speaker_stop(void)
{
	speaker_stop_requested = true;
	thread_wakeup((event_t)&speaker_wakeup);
	uint64_t end = xu_uptime_ms() + 12000;
	while (speaker_worker_live && xu_uptime_ms() < end) speaker_wait(20);
}

bool ace6_adsp_speaker_can_return(void)
{
	return !speaker_worker_live && speaker_return_safe;
}
