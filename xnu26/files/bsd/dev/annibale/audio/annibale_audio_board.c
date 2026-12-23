/* PLQ110 AudioReach client of the shared ADSP runtime. */
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <sys/ace6_adsp.h>
#include <sys/param.h>
#include "ace6_audio.h"
#include "Ace6AudioPrm.h"
#include "../adsp/ace6_adsp_dma.h"
#include "../adsp/ace6_adsp_glink.h"

extern void hakios_tl(const char *format, ...) __printflike(1, 2);

#define APM_CMD_GET_SPF_STATE     0x01001021u
#define APM_CMD_RSP_GET_SPF_STATE 0x02001007u
#define OP_MEM_MAP                0x0100100cu
#define OP_MEM_MAP_DONE           0x02001001u
#define OP_WRITE                  0x0400100au
#define OP_WRITE_DONE             0x05001004u

static volatile uint8_t *audio_dma;
static uint64_t audio_dma_address, ready_deadline;
static bool playback_ready, offer_mic;

static bool audio_reply_completes(uint32_t request, uint32_t reply, const uint32_t *words, uint32_t count)
{
	return !ace6_prm_expected_reply(request) || ace6_prm_reply_completes(request, reply, words, count);
}

static bool audio_reply_succeeded(uint32_t request, uint32_t reply, const uint32_t *words, uint32_t count)
{
	switch (request) {
	case APM_CMD_GET_SPF_STATE: return reply == APM_CMD_RSP_GET_SPF_STATE && count >= 1;
	case OP_MEM_MAP: return reply == OP_MEM_MAP_DONE && count >= 1;
	case OP_WRITE: return reply == OP_WRITE_DONE && count >= 8;
	default:
		if (ace6_prm_expected_reply(request)) return ace6_prm_reply_succeeded(request, reply, words, count);
		return reply == ACE6_GPR_BASIC_RESULT && count >= 2 && words[0] == request && words[1] == 0;
	}
}

static bool audio_gpr_send(const void *packet, uint32_t length, uint32_t wait_ms,
    uint32_t *response, uint32_t *words, uint32_t capacity)
{
	return ace6_adsp_gpr_send(packet, length, wait_ms, response, words, capacity,
	    audio_reply_completes, audio_reply_succeeded);
}

static const struct ace6_audio_transport transport = {
	.ready = ace6_adsp_gpr_ready,
	.send = audio_gpr_send,
	.set_event = ace6_adsp_gpr_set_event,
};

static bool audio_enabled(void)
{
	uint32_t enabled = 0;
	return PE_parse_boot_argn("speaker", &enabled, sizeof(enabled)) && enabled == 1;
}

static bool audio_prepare(void)
{
	return ace6_adsp_pcm_dma_start(&audio_dma, &audio_dma_address);
}

static bool audio_start(void)
{
	clock_interval_to_deadline(5, NSEC_PER_SEC, &ready_deadline);
	uint32_t mic_mode = 1;
	(void)PE_parse_boot_argn("ace6_mic", &mic_mode, sizeof(mic_mode));
	offer_mic = mic_mode == 1 || mic_mode == 2;
	return true;
}

static unsigned audio_poll(void)
{
	if (!playback_ready) {
		if (!transport.ready() && mach_absolute_time() < ready_deadline) return 5;
		if (!ace6_audio_playback_start(&transport, audio_dma, audio_dma_address)) {
			hakios_tl("ace6-speaker: GPR or amplifier initialization incomplete\n");
			ace6_adsp_pcm_dma_report_fault();
			return 0;
		}
		playback_ready = true;
		hakios_tl("ace6-speaker: ADSP and GPR ready\n");
	}
	if (!ace6_adsp_gpr_connected() || !ace6_audio_playback_alive()) {
		ace6_adsp_pcm_dma_report_fault();
		return 0;
	}
	/* Opening the published microphone starts its hardware. */
	if (offer_mic && ace6_audio_capture_ready()) {
		offer_mic = false;
		if (!ace6_audio_mic_publish(&ace6_plq110_mic)) hakios_tl("ace6-mic: device registration failed\n");
	}
	ace6_audio_mic_service();
	ace6_audio_capture_poll();
	return ace6_audio_playback_active() || ace6_audio_capture_active() ? 1 : 25;
}

static void audio_stop(void)
{
	ace6_audio_mic_remove();
	/* A graph command can finish in the feeder. Keep servicing its replies. */
	while (!ace6_audio_playback_stop()) {
		(void)ace6_adsp_glink_poll();
		assert_wait_timeout((event_t)&audio_dma, THREAD_UNINT, 10, NSEC_PER_MSEC);
		thread_block(THREAD_CONTINUE_NULL);
	}
	ace6_audio_playback_close();
	/* Drain these handlers even if the DSP discarded its GPR channel. */
	transport.set_event(ACE6_AUDIO_PLAYBACK_PORT, NULL);
	transport.set_event(ACE6_AUDIO_CAPTURE_PORT, NULL);
	ace6_audio_playback_release();
}

const struct ace6_adsp_client ace6_adsp_audio_client = {
	.enabled = audio_enabled,
	.prepare = audio_prepare,
	.start = audio_start,
	.poll = audio_poll,
	.stop = audio_stop,
	.release = ace6_adsp_pcm_dma_release,
};
