/* SPDX-License-Identifier: MIT */
/* PLQ110 ADSP lifetime for Direct Metal. The PAS sequence is shared with V59. */
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>
#include <sys/ace6_rpmh.h>
#include <sys/ace6_scm.h>
#include <sys/systm.h>
#include <sys/param.h>
#include <vm/memory_types.h>
#include <vm/vm_kern.h>
#include <sys/ace6_adsp.h>
#include "ace6_adsp_dma.h"
#include "ace6_adsp_glink.h"
#include "../ace6_apps_smmu_private.h"
#include "board.h"

extern void hakios_tl(const char *format, ...) __printflike(1, 2);
extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned);
extern void ml_io_unmap(vm_offset_t, vm_size_t);
extern const uint8_t *ace6_image_file(const char *, const char *, uint64_t *, int *);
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

static void adsp_wait(unsigned ms);

#include "XnuAdspMetadata.inc"
#include "XnuAdspDtb.inc"
#include "XnuAdspMain.inc"

static _Atomic bool adsp_stop_requested;
static _Atomic bool adsp_worker_live;
static _Atomic bool adsp_return_safe = true;
static uint32_t adsp_wakeup;
static unsigned adsp_rails_requested;
static bool adsp_handover_seen;
static bool adsp_crypto_ready;
static bool adsp_sysmon_ready;

/* The ADSP worker owns the clients' active state. */
static struct adsp_client_state {
	const struct ace6_adsp_client *ops;
	bool prepared, active;
} adsp_clients[3];
static unsigned adsp_client_count;

static bool adsp_shutdown_ack(void)
{
	/* PLQ110 remoteproc interrupt "shutdown-ack" uses SMP2P bit 7. */
	return av_sync(&ma_share_io, &ma_shared) && (ma_shared.state & (1u << 7));
}

static int adsp_stop_dsp(void *ctx)
{
	return adsp_sysmon_ready || ma_stop(ctx);
}

struct adsp_bcm {
	const char *name;
	uint8_t channels;
	uint8_t width;
	bool keepalive;
};

struct adsp_icc_path {
	const char *name;
	unsigned client;
	const struct adsp_bcm *bcms;
	unsigned count;
	bool requested;
};

/* PLQ110 routes from the Sun interconnect topology and the ADSP DT node. */
static const struct adsp_bcm adsp_rproc_bcms[] = {
	{ "MC0", 4, 4, true },
	{ "SH0", 4, 16, true },
	{ "LP0", 1, 16, false },
};
static const struct adsp_bcm adsp_crypto_bcms[] = {
	{ "MC0", 4, 4, true },
	{ "SH0", 4, 16, true },
	{ "SH1", 0, 0, false }, /* Enable mask. */
	{ "SN0", 1, 16, true },
	{ "SN3", 1, 16, false },
	{ "CE0", 1, 8, false },
};
static struct adsp_icc_path adsp_rproc = {
	.name = "rproc_ddr", .client = ACE6_RPMH_CLIENT_ADSP,
	.bcms = adsp_rproc_bcms, .count = sizeof(adsp_rproc_bcms) / sizeof(adsp_rproc_bcms[0]),
};
static struct adsp_icc_path adsp_crypto = {
	.name = "crypto_ddr", .client = ACE6_RPMH_CLIENT_ADSP_CRYPTO,
	.bcms = adsp_crypto_bcms, .count = sizeof(adsp_crypto_bcms) / sizeof(adsp_crypto_bcms[0]),
};

static bool adsp_icc_vote(struct adsp_icc_path *path, bool acquire)
{
	if (!acquire && !path->requested) return true;
	struct ace6_rpmh_bcm_vote votes[sizeof(adsp_crypto_bcms) / sizeof(adsp_crypto_bcms[0])];
	for (unsigned i = 0; i < path->count; i++) {
		const struct adsp_bcm *bcm = &path->bcms[i];
		votes[i] = (struct ace6_rpmh_bcm_vote){ .name = bcm->name, .keepalive = bcm->keepalive };
		if (acquire && bcm->width) {
			votes[i].x = ace6_rpmh_bcm_kbps(bcm->name, UINT32_MAX, bcm->width * bcm->channels);
			votes[i].y = ace6_rpmh_bcm_kbps(bcm->name, UINT32_MAX, bcm->width);
			if (!votes[i].x || !votes[i].y) {
				hakios_tl("ace6-adsp: missing %s bandwidth data for %s\n", path->name, bcm->name);
				return false;
			}
		} else if (acquire) {
			votes[i].y = 1;
		}
	}
	enum ace6_rpmh_bcm_result result = ace6_rpmh_bcm_batch(path->client, votes, path->count);
	if (result == ACE6_RPMH_BCM_COMPLETED) path->requested = acquire;
	if (result == ACE6_RPMH_BCM_UNCONFIRMED) path->requested = true;
	hakios_tl("ace6-adsp: %s %s status=%u\n", path->name, acquire ? "vote" : "release", result);
	return result == ACE6_RPMH_BCM_COMPLETED;
}

static bool adsp_rail_vote(bool acquire)
{
	static const struct { const char *name; uint32_t level; } rails[] = {
		{ "xo.lvl", ACE6_RPMPD_LEVEL_SVS },
		{ "lcx.lvl", ACE6_RPMPD_LEVEL_TURBO },
		{ "lmx.lvl", ACE6_RPMPD_LEVEL_TURBO },
	};
	bool complete = true;
	const unsigned count = sizeof(rails) / sizeof(rails[0]);
	for (unsigned step = 0; step < count; step++) {
		unsigned i = acquire ? step : count - 1 - step;
		unsigned bit = 1u << i;
		if (!acquire && !(adsp_rails_requested & bit)) continue;
		if (acquire) adsp_rails_requested |= bit;
		if (!ace6_rpmh_arc_request(ACE6_RPMH_CLIENT_ADSP, rails[i].name, acquire ? rails[i].level : 0)) {
			hakios_tl("ace6-adsp: %s %s failed\n", rails[i].name, acquire ? "vote" : "release");
			complete = false;
			if (acquire) break;
		} else if (!acquire) {
			adsp_rails_requested &= ~bit;
		}
	}
	if (complete) hakios_tl("ace6-adsp: proxy rails %s complete\n", acquire ? "vote" : "release");
	return complete;
}

static int adsp_power_prepare(void *ctx)
{
	/* qcom_q6v5_prepare sets the load state before adsp_start enables proxy rails. */
	return adsp_icc_vote(&adsp_rproc, true) && ad_prepare(ctx) && adsp_rail_vote(true);
}

static bool adsp_release_proxy(void)
{
	bool rails_released = !adsp_rails_requested || adsp_rail_vote(false);
	bool bw_released = !adsp_rproc.requested || adsp_icc_vote(&adsp_rproc, false);
	return rails_released && bw_released;
}

static bool adsp_poll_state(void)
{
	if (!av_sync(&ma_share_io, &ma_shared)) return true;
	if (ma_shared.state & 1u) return false;
	/* PLQ110 SMP2P bit 2 signals that the DSP owns its operating votes. */
	if (!adsp_handover_seen && (ma_shared.state & (1u << 2))) {
		adsp_handover_seen = true;
		hakios_tl("ace6-adsp: power handover state=%x\n", ma_shared.state);
		(void)adsp_release_proxy();
	}
	return true;
}

static struct ap_reply adsp_pas_call(void *ctx, struct ap_request request)
{
	if ((request.function == 0x42000201 || request.function == 0x42000206) && !adsp_crypto_ready) {
		adsp_crypto_ready = adsp_icc_vote(&adsp_crypto, true);
		if (!adsp_crypto_ready) return (struct ap_reply){ .status = -1 };
	}
	if (request.function == 0x42000206) {
		hakios_tl("ace6-adsp: PAS shutdown begin id=%llx handover=%u state=%x\n",
		    (unsigned long long)request.first, adsp_handover_seen, ma_shared.state);
	}
	return am_smc(ctx, request);
}

static void adsp_wait(unsigned ms)
{
	assert_wait_timeout((event_t)&adsp_wakeup, THREAD_UNINT, ms, NSEC_PER_MSEC);
	thread_block(THREAD_CONTINUE_NULL);
}

/* Sample before polling so a doorbell between draining the ring and arming
 * the wait cannot leave incoming messages for the next timer interval. */
static void adsp_wait_for_rx(uint32_t seen, unsigned ms)
{
	assert_wait_timeout((event_t)&adsp_wakeup, THREAD_UNINT, ms, NSEC_PER_MSEC);
	if (adsp_stop_requested || __atomic_load_n(&adsp_wakeup, __ATOMIC_ACQUIRE) != seen) {
		clear_wait(current_thread(), THREAD_AWAKENED);
	} else {
		thread_block(THREAD_CONTINUE_NULL);
	}
}

static bool adsp_glink_start(void)
{
	uint64_t end = xu_uptime_ms() + 5000;
	while (!adsp_stop_requested && xu_uptime_ms() < end) {
		if (!adsp_poll_state()) return false;
		struct ag_io read = { &ma_share_io, av_read, 0x200000, 0 };
		struct ag_result shared;
		ag_probe(&read, &shared);
		if (shared.queue_valid) {
			const struct ag_item *desc = &shared.item[2], *tx = &shared.item[3], *rx = &shared.item[4];
			return ace6_adsp_glink_open(ag_mapping, ad_maps[3].va, desc->offset,
			    tx->offset, tx->size, rx->offset, rx->size);
		}
		adsp_wait(5);
	}
	return false;
}

static int adsp_run(void *ctx)
{
	/* The mailbox transaction is complete. Other QMP clients may proceed. */
	if (ad_aop_locked) {
		lck_mtx_unlock(&hakios_aop_mailbox_lock);
		ad_aop_locked = 0;
	}
	if (!ma_ready(ctx)) return 0;
	adsp_crypto_ready = false;
	if (!adsp_icc_vote(&adsp_crypto, false)) return 1;
	if (!adsp_glink_start()) {
		hakios_tl("ace6-adsp: GLINK queue setup failed\n");
		return 1;
	}

	bool rx_irq = ace6_adsp_glink_watch(&adsp_wakeup);
	hakios_tl("ace6-adsp: GLINK RX uses %s\n", rx_irq ? "LPASS IPCC" : "timer polling");
	unsigned active = 0;
	for (unsigned i = 0; i < adsp_client_count && !adsp_stop_requested; i++) {
		struct adsp_client_state *client = &adsp_clients[i];
		client->active = client->prepared && client->ops->start();
		active += client->active;
	}

	uint64_t next_state_check = 0;
	while (active && !adsp_stop_requested) {
		uint32_t seen = __atomic_load_n(&adsp_wakeup, __ATOMIC_ACQUIRE);
		uint64_t now = xu_uptime_ms();
		if (now >= next_state_check) {
			if (!adsp_poll_state()) {
				ace6_adsp_glink_abort();
				break;
			}
			next_state_check = now + 250;
		}
		if (!ace6_adsp_glink_poll()) break;
		unsigned wait_ms = 25;
		for (unsigned i = 0; i < adsp_client_count; i++) {
			struct adsp_client_state *client = &adsp_clients[i];
			if (!client->active) continue;
			unsigned interval = client->ops->poll();
			if (interval) {
				wait_ms = MIN(wait_ms, interval);
			} else {
				client->ops->stop();
				client->active = false;
				active--;
			}
		}
		if (active) adsp_wait_for_rx(seen, wait_ms);
	}

	if (adsp_stop_requested) {
		for (unsigned i = 0; i < adsp_client_count; i++) {
			struct adsp_client_state *client = &adsp_clients[i];
			if (!client->active || !client->ops->quiesce) continue;
			uint64_t end = xu_uptime_ms() + 5500;
			while (xu_uptime_ms() < end && ace6_adsp_glink_poll()) {
				unsigned interval = client->ops->quiesce();
				if (!interval) break;
				adsp_wait(interval);
			}
			if (xu_uptime_ms() >= end) hakios_tl("ace6-adsp: client quiesce timed out\n");
		}
	}
	for (unsigned i = adsp_client_count; i > 0; i--) {
		struct adsp_client_state *client = &adsp_clients[i - 1];
		if (client->active) client->ops->stop();
		client->active = false;
	}
	ace6_adsp_glink_close_gpr();
	if (adsp_stop_requested) adsp_sysmon_ready = ace6_adsp_sysmon_stop(adsp_shutdown_ack);
	return 1;
}

static void adsp_unmap_window(vm_offset_t va, vm_size_t size)
{
	vm_offset_t page = trunc_page(va);
	ml_io_unmap(page, round_page(va - page + size));
}

static bool adsp_prepare(void)
{
	uint64_t size = 0;
	hakios_tl("ace6-adsp: validating Boot firmware\n");
	int disk = -1;
	ad_source = ace6_image_file("fw", "ace6-adsp.bin", &size, &disk);
	hakios_tl("ace6-adsp: firmware lookup md%d bytes=%llu\n", disk, (unsigned long long)size);
	static const uint8_t expected[32] = ACE6_ADSP_FW_SHA256_BYTES;
	struct af_result firmware;
	af_validate(ad_source, size, expected, af_xnu_digest, &firmware);
	if (firmware.code) {
		hakios_tl("ace6-adsp: firmware validation failed (%u)\n", firmware.code);
		return false;
	}
	hakios_tl("ace6-adsp: firmware validated, segments available in %u files\n", firmware.files);
	ai_plan_make(ad_source, size, 0, &am_main);
	ai_plan_make(ad_source, size, 1, &am_dtb);
	if (am_main.code || am_dtb.code || am_main.metadata_bytes > AP_METADATA_SLOT ||
	    am_dtb.metadata_bytes > AP_METADATA_SLOT || am_main.memory_bytes != 0x5080000 ||
	    am_dtb.memory_bytes != 0x27000) return false;

	/* Firmware validation is independent of the power state of the Apps SMMU. */
	uint64_t end = xu_uptime_ms() + 30000;
	while (!adsp_stop_requested && !ace6_apps_smmu_ready() && xu_uptime_ms() < end) adsp_wait(50);
	if (adsp_stop_requested || !ace6_apps_smmu_ready()) return false;

	hakios_tl("ace6-adsp: mapping PLQ110 PAS and SMEM windows\n");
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
	hakios_tl("ace6-adsp: PLQ110 windows mapped\n");
	/* Verify that GLINK describes an untouched APPS/ADSP cold partition before PAS. */
	struct ag_io read = { &ma_share_io, av_read, 0x200000, 0 };
	struct ag_result shared;
	ag_probe(&read, &shared);
	hakios_tl("ace6-adsp: cold SMEM layout code=%u mask=%x entries=%u\n",
	    shared.code, shared.mask, shared.entries);
	if (shared.code || shared.mask != 12 || shared.entries != 2) return false;
	unsigned prepared = 0;
	for (unsigned i = 0; i < adsp_client_count && !adsp_stop_requested; i++) {
		struct adsp_client_state *client = &adsp_clients[i];
		client->prepared = !client->ops->prepare || client->ops->prepare();
		/* Roll back partial mappings before starting firmware for other clients. */
		if (!client->prepared && client->ops->release && !client->ops->release()) return false;
		prepared += client->prepared;
	}
	if (!prepared || adsp_stop_requested) return false;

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

static void adsp_unmap(void)
{
	if (am_mapping) {
		volatile uint8_t *meta = (void *)am_mapping;
		for (unsigned i = 0; i < AP_METADATA_BYTES; i++) meta[i] = 0;
		xu_fence();
		adsp_unmap_window(am_mapping, AP_METADATA_BYTES);
	}
	if (ma_main_image) adsp_unmap_window(ma_main_image, am_main.memory_bytes);
	if (ad_image) adsp_unmap_window(ad_image, am_dtb.memory_bytes);
	if (ma_hwlock) adsp_unmap_window(ma_hwlock, 0x1000);
	if (ag_mapping) adsp_unmap_window(ag_mapping, 0x200000);
	for (unsigned i = 0; i < sizeof(ad_maps) / sizeof(ad_maps[0]); i++) {
		if (ad_maps[i].va) adsp_unmap_window(ad_maps[i].va, ad_maps[i].size);
	}
}

static int adsp_finish(void *ctx)
{
	ace6_adsp_glink_close();
	if (ad_qmp.on_sent && !ad_aop_locked) {
		lck_mtx_lock(&hakios_aop_mailbox_lock);
		ad_aop_locked = 1;
	}
	return ma_finish(ctx);
}

static void adsp_worker(__unused void *arg, __unused wait_result_t result)
{
	if (!adsp_stop_requested && adsp_prepare()) {
		am_auth_profile = am_main_profile = 1;
		struct ab_io io = { { NULL, adsp_pas_call }, NULL, adsp_power_prepare, ad_load, ma_load,
		    ma_allocate, adsp_run, adsp_stop_dsp, adsp_finish };
		ab_run(&io, &ma_state);
		am_auth_authorized = am_main_authorized = 0;
		if (ad_aop_locked) {
			lck_mtx_unlock(&hakios_aop_mailbox_lock);
			ad_aop_locked = 0;
		}
		if (ma_state.pinned || am_main_unsafe || (ad_qmp.on_sent && !ad_qmp.off_sent) ||
		    ad_qmp.pending || ad_qmp.link_owned || ad_qmp.channel_owned) {
			adsp_return_safe = false;
		}
	} else {
		hakios_tl("ace6-adsp: board preparation did not complete\n");
	}
	if (adsp_return_safe) {
		bool crypto_released = !adsp_crypto.requested || adsp_icc_vote(&adsp_crypto, false);
		bool proxy_released = adsp_release_proxy();
		bool clients_released = true;
		for (unsigned i = adsp_client_count; i > 0; i--) {
			const struct ace6_adsp_client *ops = adsp_clients[i - 1].ops;
			if (ops->release && !ops->release()) clients_released = false;
		}
		adsp_unmap();
		adsp_return_safe = crypto_released && proxy_released && clients_released;
	}
	hakios_tl("ace6-adsp: exit phase=%u code=%u ready=%u ack=%u PAS=%u/%u safe=%u\n",
	    ma_state.phase, ma_state.code, ma_state.ready, ma_state.stop_ack,
	    ma_state.main_shutdown, ma_state.dtb_shutdown, (unsigned)adsp_return_safe);
	adsp_worker_live = false;
	thread_wakeup((event_t)&adsp_wakeup);
	thread_terminate(current_thread());
}

void ace6_adsp_init(const struct ace6_adsp_client *const *clients, unsigned count)
{
	if (!hakios_board_has(HAKIOS_HAS_GPU_A830) || !hakios_board_has(HAKIOS_HAS_TOUCH_S3910) ||
	    adsp_stop_requested || count > sizeof(adsp_clients) / sizeof(adsp_clients[0])) return;
	for (unsigned i = 0; i < count; i++) {
		if (clients[i]->enabled()) adsp_clients[adsp_client_count++].ops = clients[i];
	}
	if (!adsp_client_count) return;

	adsp_worker_live = true;
	thread_t thread;
	if (kernel_thread_start(adsp_worker, NULL, &thread) == KERN_SUCCESS) {
		thread_set_thread_name(thread, "ace6-adsp");
		thread_deallocate(thread);
	} else {
		adsp_worker_live = false;
	}
}

void ace6_adsp_stop(void)
{
	adsp_stop_requested = true;
	thread_wakeup((event_t)&adsp_wakeup);
	uint64_t end = xu_uptime_ms() + 12000;
	while (adsp_worker_live && xu_uptime_ms() < end) adsp_wait(20);
}

bool ace6_adsp_can_return(void)
{
	return !adsp_worker_live && adsp_return_safe;
}
