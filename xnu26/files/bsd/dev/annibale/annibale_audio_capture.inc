/* AudioReach capture topology adapted from REDMI K90 HakiOS (1b4dba3).
 * The PLQ110 board supplies WCD939x input routing independently of the graph. */
#include "Ace6AudioCapture.h"
#include "Ace6AudioPrm.h"
#include "PLQ110MicRoute.h"

#define CAP_PORT               ACE6_AUDIO_CAPTURE_PORT
#define CAP_SG_STREAM          0x4003u
#define CAP_SG_CODEC           0x4007u
#define CAP_IID_RD_SHMEM       0x6021u
#define CAP_IID_PCM_ENC        0x6022u
#define CAP_IID_PCM_CNV        0x6023u
#define CAP_IID_MFC            0x6025u
#define CAP_IID_CODEC          0x6071u
#define CAP_MOD_RD_SHMEM       0x07001001u
#define CAP_MOD_PCM_ENC        0x07001004u
#define CAP_MOD_MFC            0x07001015u
#define CAP_MOD_CODEC_DMA      0x07001024u
#define CAP_GRAPH_CODEC        1u
#define CAP_GRAPH_STREAM       2u
#define CAP_DMA_TIMEOUT_MS     500u
#define CAP_PRM_IID            2u
#define CAP_HW_EP_MF           0x08001017u
#define CAP_HW_EP_FRAME_SIZE   0x08001018u
#define CAP_HW_EP_POWER_MODE   0x08001176u
#define CAP_CODEC_DMA_INTF     0x08001063u

_Static_assert(ACE6_CAPTURE_DMA_LIMIT == CMD_OFFSET, "AudioReach DMA layout mismatch");
_Static_assert(SLOTS * PERIOD_BYTES <= ACE6_CAPTURE_DMA_OFFSET, "playback overlaps capture");
_Static_assert(ACE6_CAPTURE_RATE == PLQ110_MIC_RATE && ACE6_CAPTURE_CHANNELS == PLQ110_MIC_CHANNELS,
    "PCM ring does not match the PLQ110 handset route");

/* GLINK RX takes only capture_slots_lock. Command ownership and PCM delivery
 * use capture_control. RX callbacks cannot send commands. */
static LCK_GRP_DECLARE(capture_group, "ace6-capture");
static LCK_MTX_DECLARE(capture_control, &capture_group);
static LCK_SPIN_DECLARE(capture_slots_lock, &capture_group);
static struct ace6_audio_capture_client capture_client;
static struct ace6_capture_slot capture_slots[ACE6_CAPTURE_SLOTS];
static _Atomic bool capture_available;
static _Atomic bool capture_active;
static struct capture_reply_error {
	uint32_t opcode, token, length;
	uint32_t words[sizeof(struct ace6_capture_done) / sizeof(uint32_t)];
} capture_reply_error;
static unsigned capture_open, capture_started;
static uint32_t capture_read_cursor, capture_write_cursor;
static uint64_t capture_deadline;
static bool capture_trace;
static struct capture_levels {
	uint64_t frames;
	uint64_t nonzero[ACE6_CAPTURE_CHANNELS];
	unsigned peak[ACE6_CAPTURE_CHANNELS];
} capture_levels;

enum ace6_audio_prm_result
ace6_audio_capture_prm(const struct ace6_prm_resource *resource, bool acquire)
{
	struct gpr_pkt p;
	uint32_t request = acquire ? ACE6_PRM_REQUEST_HW_RSC : ACE6_PRM_RELEASE_HW_RSC;
	uint32_t param_id = resource->parameter;
	gpr_begin(&p, CAP_PORT, CAP_PRM_IID, request);
	uint32_t cmd = gpr_cmd_begin(&p);
	uint32_t param = gpr_param_begin(&p, CAP_PRM_IID, param_id);
	uint32_t payload[5];
	unsigned count = ace6_prm_resource_words(resource, acquire, payload);
	for (unsigned i = 0; i < count; i++) gpr_put32(&p, payload[i]);
	/* PRM sends one packed parameter. Its length excludes APM alignment. */
	gpr_set32(&p, param + 8, p.len - param - 16);
	gpr_cmd_end(&p, cmd);
	gpr_finish(&p);
	uint32_t reply = 0, words[2] = {0};
	bool ok = reach_send_cmd(p.buf, p.len, acquire ? "PRM acquire" : "PRM release", &reply, words, 2);
	if (reply == ace6_prm_expected_reply(request) && words[0] != param_id) return ACE6_AUDIO_PRM_UNCONFIRMED;
	if (ok)
		return ACE6_AUDIO_PRM_APPLIED;
	if (words[1] != 0 && (reply == ace6_prm_expected_reply(request) ||
	    (reply == ACE6_GPR_BASIC_RESULT && words[0] == request))) {
		if (!acquire && words[1] == AR_ENOTEXIST) return ACE6_AUDIO_PRM_APPLIED;
		return ACE6_AUDIO_PRM_REJECTED;
	}
	return ACE6_AUDIO_PRM_UNCONFIRMED;
}

static bool
capture_graph_cmd(uint32_t op, uint32_t subgraph, const char *label)
{
	struct gpr_pkt p;
	gpr_graph_cmd_packet(&p, CAP_PORT, op, subgraph);
	uint32_t reply = 0, result[2] = {0};
	bool ok = reach_send_cmd(p.buf, p.len, label, &reply, result, 2);
	/* A timed-out OPEN or START may have taken effect. During cleanup an
	 * explicit 'does not exist' also establishes graph quiescence. */
	return reply == GPR_BASIC_RSP_RESULT && (ok || ((op == OP_GRAPH_CLOSE || op == OP_GRAPH_STOP) &&
	    result[0] == op && result[1] == AR_ENOTEXIST));
}

static bool
capture_codec_format(void)
{
	struct gpr_pkt p;
	/* The PLQ110 calibration precedes the active format and RXTX selection. */
	gpr_begin(&p, CAP_PORT, CAP_IID_CODEC, OP_SET_CFG);
	uint32_t cmd = gpr_cmd_begin(&p);
	uint32_t at = gpr_param_begin(&p, CAP_IID_CODEC, CAP_HW_EP_FRAME_SIZE);
	gpr_put32(&p, 1); /* endpoint frame size factor */
	gpr_param_end_exact(&p, at);
	at = gpr_param_begin(&p, CAP_IID_CODEC, CAP_HW_EP_POWER_MODE);
	gpr_put32(&p, 2); /* allow LPI with XO shutdown disabled */
	gpr_param_end_exact(&p, at);
	gpr_cmd_end(&p, cmd);
	gpr_finish(&p);
	if (!gpr_send_command(&p, "SET_CFG CAPTURE ENDPOINT CAL")) return false;

	gpr_begin(&p, CAP_PORT, CAP_IID_CODEC, OP_SET_CFG);
	cmd = gpr_cmd_begin(&p);
	at = gpr_param_begin(&p, CAP_IID_CODEC, CAP_HW_EP_MF);
	gpr_put32(&p, ACE6_CAPTURE_RATE);
	gpr_put16(&p, PLQ110_MIC_INPUT_BITS);
	gpr_put16(&p, ACE6_CAPTURE_CHANNELS);
	gpr_put32(&p, 1); /* fixed point */
	gpr_param_end_exact(&p, at);
	gpr_cmd_end(&p, cmd);
	gpr_finish(&p);
	if (!gpr_send_command(&p, "SET_CFG CAPTURE HW_EP_MF")) return false;

	gpr_begin(&p, CAP_PORT, CAP_IID_CODEC, OP_SET_CFG);
	cmd = gpr_cmd_begin(&p);
	at = gpr_param_begin(&p, CAP_IID_CODEC, CAP_CODEC_DMA_INTF);
	gpr_put32(&p, PLQ110_MIC_LPAIF);
	gpr_put32(&p, PLQ110_MIC_DMA_INTF);
	gpr_put32(&p, plq110_mic_dma_mask());
	gpr_param_end_exact(&p, at);
	gpr_cmd_end(&p, cmd);
	gpr_finish(&p);
	return gpr_send_command(&p, "SET_CFG CAPTURE CODEC_DMA");
}

static bool
capture_stream_format(void)
{
	struct gpr_pkt p;
	gpr_begin(&p, CAP_PORT, APM_IID, OP_SET_CFG);
	uint32_t cmd = gpr_cmd_begin(&p);
	uint32_t at = gpr_param_begin(&p, CAP_IID_MFC, 0x08001024); /* MFC_OUTPUT_MEDIA_FORMAT */
	gpr_put32(&p, ACE6_CAPTURE_RATE);
	gpr_put16(&p, 16);
	gpr_put16(&p, ACE6_CAPTURE_CHANNELS);
	gpr_put16(&p, 1);
	gpr_put16(&p, 2);
	gpr_param_end_exact(&p, at);
	const uint32_t pcm_iids[] = { CAP_IID_PCM_CNV, CAP_IID_PCM_ENC };
	for (unsigned i = 0; i < sizeof(pcm_iids) / sizeof(pcm_iids[0]); i++) {
		at = gpr_param_begin(&p, pcm_iids[i], 0x08001008); /* PCM_OUTPUT_FORMAT_CFG */
		gpr_put32(&p, 1); gpr_put32(&p, 0x09001000); gpr_put32(&p, 18);
		gpr_put16(&p, 16); gpr_put16(&p, 1); gpr_put16(&p, 16); gpr_put16(&p, 15);
		gpr_put16(&p, 1); gpr_put16(&p, 1); gpr_put16(&p, 0);
		gpr_put16(&p, ACE6_CAPTURE_CHANNELS);
		gpr_put8(&p, 1); gpr_put8(&p, 2);
		gpr_param_end_exact(&p, at);
	}
	gpr_cmd_end(&p, cmd);
	gpr_finish(&p);
	return gpr_send_command(&p, "SET_CFG CAPTURE PCM");
}

static bool
capture_build_graphs(void)
{
	static const struct reach_module codec[] = { { CAP_MOD_CODEC_DMA, CAP_IID_CODEC, 0, 1 } };
	static const struct reach_module stream[] = {
		{ CAP_MOD_RD_SHMEM, CAP_IID_RD_SHMEM, 1, 0 },
		{ CAP_MOD_PCM_ENC, CAP_IID_PCM_ENC, 1, 1 },
		{ MOD_PCM_CNV, CAP_IID_PCM_CNV, 1, 1 },
		{ CAP_MOD_MFC, CAP_IID_MFC, 1, 1 },
	};
	static const struct reach_link links[] = {
		{ CAP_IID_CODEC, CAP_IID_MFC }, { CAP_IID_MFC, CAP_IID_PCM_CNV },
		{ CAP_IID_PCM_CNV, CAP_IID_PCM_ENC }, { CAP_IID_PCM_ENC, CAP_IID_RD_SHMEM },
	};
	struct gpr_pkt p;

	/* Match the stock device subgraph and its Low Power Island container. */
	gpr_graph_open(&p, CAP_PORT, CAP_SG_CODEC, 1, UINT32_MAX, 4, APM_HEAP_LOW_POWER,
	    codec, 1, NULL, 0);
	capture_open |= CAP_GRAPH_CODEC;
	if (!gpr_send_command(&p, "OPEN CAPTURE CODEC") || !capture_codec_format()) return false;
	gpr_graph_open(&p, CAP_PORT, CAP_SG_STREAM, 1, 2, 1, 0, stream, 4, links, 4);
	capture_open |= CAP_GRAPH_STREAM;
	if (!gpr_send_command(&p, "OPEN CAPTURE STREAM") || !capture_stream_format()) return false;

	if (!capture_graph_cmd(OP_GRAPH_PREPARE, CAP_SG_CODEC, "PREPARE CAPTURE CODEC") ||
	    !capture_graph_cmd(OP_GRAPH_PREPARE, CAP_SG_STREAM, "PREPARE CAPTURE STREAM")) return false;
	capture_started |= CAP_GRAPH_STREAM;
	if (!capture_graph_cmd(OP_GRAPH_START, CAP_SG_STREAM, "START CAPTURE STREAM")) return false;
	capture_started |= CAP_GRAPH_CODEC;
	return capture_graph_cmd(OP_GRAPH_START, CAP_SG_CODEC, "START CAPTURE CODEC");
}

static bool
capture_close_graphs(void)
{
	if ((capture_started & CAP_GRAPH_CODEC) && capture_graph_cmd(OP_GRAPH_STOP, CAP_SG_CODEC, "STOP CAPTURE CODEC"))
		capture_started &= ~CAP_GRAPH_CODEC;
	if ((capture_started & CAP_GRAPH_STREAM) && capture_graph_cmd(OP_GRAPH_STOP, CAP_SG_STREAM, "STOP CAPTURE STREAM"))
		capture_started &= ~CAP_GRAPH_STREAM;
	/* CLOSE is also needed if an unacknowledged START never ran and STOP
	 * was rejected. Only acknowledged closure releases graph ownership. */
	if ((capture_open & CAP_GRAPH_STREAM) && capture_graph_cmd(OP_GRAPH_CLOSE, CAP_SG_STREAM, "CLOSE CAPTURE STREAM")) {
		capture_open &= ~CAP_GRAPH_STREAM;
		capture_started &= ~CAP_GRAPH_STREAM;
	}
	if ((capture_open & CAP_GRAPH_CODEC) && capture_graph_cmd(OP_GRAPH_CLOSE, CAP_SG_CODEC, "CLOSE CAPTURE CODEC")) {
		capture_open &= ~CAP_GRAPH_CODEC;
		capture_started &= ~CAP_GRAPH_CODEC;
	}
	return capture_open == 0;
}

static bool
capture_event(uint32_t src, uint32_t dst, uint32_t opcode, uint32_t token, const void *payload, uint32_t len)
{
	if (src != CAP_IID_RD_SHMEM || dst != CAP_PORT ||
	    (opcode != ACE6_CAPTURE_RD_DONE && opcode != GPR_BASIC_RSP_RESULT)) return false;

	lck_spin_lock(&capture_slots_lock);
	bool rejected = false;
	if (opcode == ACE6_CAPTURE_RD_DONE) {
		rejected = ace6_capture_complete(capture_slots, dsp_address + ACE6_CAPTURE_DMA_OFFSET,
		    map_handle, token, payload, len) == ACE6_CAPTURE_INVALID;
	} else if (len >= 8) {
		uint32_t reply[2];
		memcpy(reply, payload, sizeof(reply));
		if (token && reply[0] == ACE6_CAPTURE_RD_BUFFER && reply[1] != 0) {
			for (unsigned i = 0; i < ACE6_CAPTURE_SLOTS; i++) {
				if (capture_slots[i].token == token && !capture_slots[i].done) rejected = true;
			}
		}
	}
	if (rejected && !capture_reply_error.opcode) {
		capture_reply_error = (struct capture_reply_error){ .opcode = opcode, .token = token, .length = len };
		if (payload) memcpy(capture_reply_error.words, payload, MIN(len, sizeof(capture_reply_error.words)));
	}
	lck_spin_unlock(&capture_slots_lock);
	return true;
}

static bool
capture_submit(unsigned slot)
{
	struct gpr_pkt p;
	gpr_begin(&p, CAP_PORT, CAP_IID_RD_SHMEM, ACE6_CAPTURE_RD_BUFFER);
	uint64_t addr = dsp_address + ACE6_CAPTURE_DMA_OFFSET + slot * ACE6_CAPTURE_PERIOD_BYTES;
	gpr_put32(&p, (uint32_t)addr);
	gpr_put32(&p, (uint32_t)(addr >> 32));
	gpr_put32(&p, map_handle);
	gpr_put32(&p, ACE6_CAPTURE_PERIOD_BYTES);
	for (unsigned i = 0; i < 4; i++) gpr_put32(&p, 0); /* no metadata buffer */
	gpr_finish(&p);
	uint32_t token;
	memcpy(&token, p.buf + 16, sizeof(token));
	lck_spin_lock(&capture_slots_lock);
	capture_slots[slot] = (struct ace6_capture_slot){ .token = token };
	lck_spin_unlock(&capture_slots_lock);
	return transport.send(p.buf, p.len, 0, NULL, NULL, 0);
}

static void
capture_consume(unsigned slot, const struct ace6_capture_slot *done)
{
	uintptr_t va = (uintptr_t)reach_buffer + ACE6_CAPTURE_DMA_OFFSET + slot * ACE6_CAPTURE_PERIOD_BYTES;
	for (uintptr_t line = va; line < va + ACE6_CAPTURE_PERIOD_BYTES; line += 64) {
		__asm__ volatile("dc ivac, %0" :: "r"(line) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
	const int16_t *pcm = (const int16_t *)va;
	unsigned frames = done->size / ACE6_CAPTURE_FRAME_BYTES;
	/* Local bring-up: report only aggregate levels, before selecting a channel. */
	if (capture_trace) {
		for (unsigned frame = 0; frame < frames; frame++) {
			for (unsigned ch = 0; ch < ACE6_CAPTURE_CHANNELS; ch++) {
				int sample = pcm[frame * ACE6_CAPTURE_CHANNELS + ch];
				unsigned level = (unsigned)(sample < 0 ? -sample : sample);
				capture_levels.nonzero[ch] += level != 0;
				capture_levels.peak[ch] = MAX(capture_levels.peak[ch], level);
			}
		}
		capture_levels.frames += frames;
	}
	capture_client.receive(pcm, frames);
}

static bool
capture_stop_locked(void)
{
	if (!capture_client.disable_input) return true;
	capture_active = false;
	transport.set_event(CAP_PORT, NULL);
	if (capture_trace) {
		say("capture DMA levels: %llu frames, slots 0/1 peak %u/%u, nonzero %llu/%llu\n",
		    (unsigned long long)capture_levels.frames, capture_levels.peak[0], capture_levels.peak[1],
		    (unsigned long long)capture_levels.nonzero[0], (unsigned long long)capture_levels.nonzero[1]);
	}
	if (!capture_close_graphs() || !capture_client.disable_input()) return false;
	capture_client = (struct ace6_audio_capture_client){ 0 };
	return true;
}

bool
ace6_audio_capture_start(const struct ace6_audio_capture_client *client)
{
	if (!client || !client->prepare_input || !client->start_input || !client->disable_input || !client->receive) return false;
	lck_mtx_lock(&capture_control);
	if (!capture_available || capture_client.disable_input || !transport.ready()) {
		lck_mtx_unlock(&capture_control);
		return false;
	}
	capture_client = *client;
	capture_levels = (struct capture_levels){ 0 };
	capture_read_cursor = capture_write_cursor = 0;
	capture_reply_error.opcode = 0;
	memset(capture_slots, 0, sizeof(capture_slots));
	/* Flush dirty lines left by initialization of the shared DMA mapping. */
	ace6_audio_dma_publish(reach_buffer + ACE6_CAPTURE_DMA_OFFSET, ACE6_CAPTURE_DMA_LIMIT - ACE6_CAPTURE_DMA_OFFSET);
	/* PLQ110 starts the DSP graph before powering up the capture widgets. */
	bool started = client->prepare_input() && capture_build_graphs() && client->start_input();
	if (started) {
		transport.set_event(CAP_PORT, capture_event);
		clock_interval_to_deadline(CAP_DMA_TIMEOUT_MS, NSEC_PER_MSEC, &capture_deadline);
		capture_active = true;
	} else if (!capture_stop_locked()) {
		say("capture setup failed and the input could not be released\n");
	}
	lck_mtx_unlock(&capture_control);
	return started;
}

bool
ace6_audio_capture_stop(void)
{
	lck_mtx_lock(&capture_control);
	bool stopped = capture_stop_locked();
	lck_mtx_unlock(&capture_control);
	return stopped;
}

bool
ace6_audio_capture_active(void)
{
	return capture_active;
}

bool
ace6_audio_capture_ready(void)
{
	return capture_available;
}

void
ace6_audio_capture_poll(void)
{
	if (!capture_active || !lck_mtx_try_lock(&capture_control)) return;
	if (!capture_active) goto out;
	if (capture_client.poll_input && !capture_client.poll_input()) {
		say("capture input update failed\n");
		if (!capture_stop_locked()) say("capture teardown incomplete\n");
		goto out;
	}
	bool failed = false;
	const char *failure = "timed out";
	struct capture_reply_error response = { 0 };
	while (capture_read_cursor != capture_write_cursor) {
		unsigned slot = capture_read_cursor % ACE6_CAPTURE_SLOTS;
		lck_spin_lock(&capture_slots_lock);
		struct ace6_capture_slot done = capture_slots[slot];
		failed = capture_reply_error.opcode != 0;
		if (failed) response = capture_reply_error;
		lck_spin_unlock(&capture_slots_lock);
		if (!done.done || failed) break;
		if (done.size != 0) {
			capture_consume(slot, &done);
			clock_interval_to_deadline(CAP_DMA_TIMEOUT_MS, NSEC_PER_MSEC, &capture_deadline);
		}
		capture_read_cursor++;
	}
	if (!failed && mach_absolute_time() < capture_deadline) {
		while (capture_write_cursor - capture_read_cursor < ACE6_CAPTURE_SLOTS) {
			if (!capture_submit(capture_write_cursor % ACE6_CAPTURE_SLOTS)) {
				failure = "submission failed";
				failed = true;
				break;
			}
			capture_write_cursor++;
		}
		if (!failed) goto out;
	}
	if (response.opcode == ACE6_CAPTURE_RD_DONE) {
		say("capture DMA invalid completion: token %u len %u status %#x map %#x size %u metadata status %#x size %u\n",
		    response.token, response.length, response.words[0], response.words[3], response.words[4],
		    response.words[9], response.words[13]);
	} else if (response.opcode) {
		say("capture DMA read rejected: token %u len %u command %#x status %#x\n",
		    response.token, response.length, response.words[0], response.words[1]);
	}
	say("capture DMA stopped: issued %u, consumed %u, %s\n", capture_write_cursor, capture_read_cursor,
	    response.opcode ? "invalid response" : failure);
	if (!capture_stop_locked()) say("capture teardown incomplete\n");
out:
	lck_mtx_unlock(&capture_control);
}

static void
capture_publish(void)
{
	lck_mtx_lock(&capture_control);
	uint32_t mic_mode = 0;
	capture_trace = PE_parse_boot_argn("ace6_mic", &mic_mode, sizeof(mic_mode)) && mic_mode == 2;
	capture_available = true;
	lck_mtx_unlock(&capture_control);
}

static bool
capture_shutdown(void)
{
	lck_mtx_lock(&capture_control);
	capture_available = false;
	bool stopped = capture_stop_locked();
	if (!stopped) say("capture resources held until ADSP shutdown\n");
	lck_mtx_unlock(&capture_control);
	return stopped;
}
