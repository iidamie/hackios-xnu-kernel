/* Host regression for AudioReach capture completions, DMA bounds and HAL reads. */
#include <assert.h>
#include <stdio.h>
#include "../../xnu26/files/bsd/dev/annibale/audio/Ace6AudioCapture.h"
#include "../../xnu26/files/bsd/dev/annibale/audio/PLQ110MicRoute.h"

/* Model complete 20 ms DSP deliveries and an equally clocked HAL. The
 * first read may race a delivery. Once started every request must fit. */
static void
check_cadence(unsigned frames, unsigned first)
{
	const unsigned period = ACE6_CAPTURE_PERIOD_FRAMES;
	unsigned read = 0;
	for (unsigned t = first; t <= ACE6_CAPTURE_RATE; t += frames) {
		unsigned available = (t / period) * period - read;
		assert(available <= ACE6_CAPTURE_RING_FRAMES);
		if (!read && available < ace6_capture_prime_frames(frames)) continue;
		assert(available >= frames);
		read += frames;
	}
	assert(read > 0);
}

int
main(void)
{
	assert(ace6_capture_prime_frames(480) == 1920);
	assert(ace6_capture_prime_frames(960) == 1920);
	assert(ace6_capture_prime_frames(1104) == 2064);
	assert(ace6_capture_prime_frames(1136) == 2096);
	assert(ace6_capture_prime_frames(UINT32_MAX) == 4096 + 960);
	const unsigned requests[] = { 480, 960, 961, 1024, 1104, 1136, 1920, 2048, 4096 };
	for (unsigned i = 0; i < sizeof(requests) / sizeof(requests[0]); i++) {
		for (unsigned first = 0; first < requests[i]; first++) check_cadence(requests[i], first);
	}
	puts("Microphone priming and 48 kHz read cadence passed");

	assert(PLQ110_MIC_CHANNELS == ACE6_CAPTURE_CHANNELS && plq110_mic_dma_mask() == 3u);
	assert(plq110_handset_mic[0].master_port == 4 && plq110_handset_mic[0].smic_mux == 10);
	assert(plq110_handset_mic[1].master_port == 3 && plq110_handset_mic[1].smic_mux == 5);
	const uint64_t base = UINT64_C(0x19d000000) + ACE6_CAPTURE_DMA_OFFSET;
	const uint32_t handle = 13;
	struct ace6_capture_slot slots[ACE6_CAPTURE_SLOTS] = { { .token = 20 }, { .token = 21 } };
	uint64_t address = base + ACE6_CAPTURE_PERIOD_BYTES;
	/* Native AudioReach v2 wire layout. Word 5 is the timestamp, not an offset. */
	uint32_t reply[14] = {
		0, (uint32_t)address, (uint32_t)(address >> 32), handle, 1600,
		0x12345679, 0x87654321, 0x80000000, 1,
		0, 0, 0, 0, 0,
	};
	assert(ace6_capture_complete(slots, base, handle, 21, reply, sizeof(reply)) == ACE6_CAPTURE_COMPLETE);
	assert(slots[1].done && slots[1].size == 1600);
	assert(!slots[0].done);
	assert(ace6_capture_complete(slots, base, handle, 21, reply, sizeof(reply)) == ACE6_CAPTURE_STALE);
	slots[1] = (struct ace6_capture_slot){ .token = 51 };
	assert(ace6_capture_complete(slots, base, handle, 21, reply, sizeof(reply)) == ACE6_CAPTURE_STALE);
	assert(ace6_capture_complete(slots, base, handle, 0, reply, sizeof(reply)) == ACE6_CAPTURE_STALE);

	assert(ace6_capture_complete(slots, base, handle, 51, reply, sizeof(reply) - 4) == ACE6_CAPTURE_INVALID);
	assert(ace6_capture_complete(slots, base, handle + 1, 51, reply, sizeof(reply)) == ACE6_CAPTURE_INVALID);
	assert(ace6_capture_complete(slots, base, handle, 20, reply, sizeof(reply)) == ACE6_CAPTURE_INVALID);
	reply[0] = 1;
	assert(ace6_capture_complete(slots, base, handle, 51, reply, sizeof(reply)) == ACE6_CAPTURE_INVALID);
	reply[0] = 0;
	reply[9] = 1;
	assert(ace6_capture_complete(slots, base, handle, 51, reply, sizeof(reply)) == ACE6_CAPTURE_INVALID);
	reply[9] = 0;
	reply[13] = 4;
	assert(ace6_capture_complete(slots, base, handle, 51, reply, sizeof(reply)) == ACE6_CAPTURE_INVALID);
	reply[13] = 0;
	uint32_t unexpected_layout[15] = { 0 };
	memcpy(unexpected_layout, reply, sizeof(reply));
	assert(ace6_capture_complete(slots, base, handle, 51, unexpected_layout, sizeof(unexpected_layout)) == ACE6_CAPTURE_INVALID);
	reply[4] = UINT32_MAX;
	assert(ace6_capture_complete(slots, base, handle, 51, reply, sizeof(reply)) == ACE6_CAPTURE_INVALID);
	reply[4] = ACE6_CAPTURE_PERIOD_BYTES + ACE6_CAPTURE_FRAME_BYTES;
	assert(ace6_capture_complete(slots, base, handle, 51, reply, sizeof(reply)) == ACE6_CAPTURE_INVALID);
	reply[4] = 7;
	assert(ace6_capture_complete(slots, base, handle, 51, reply, sizeof(reply)) == ACE6_CAPTURE_INVALID);
	assert(!slots[1].done && slots[1].token == 51);

	reply[4] = ACE6_CAPTURE_PERIOD_BYTES;
	assert(ace6_capture_complete(slots, base, handle, 51, reply, sizeof(reply)) == ACE6_CAPTURE_COMPLETE);
	assert(slots[1].done && slots[1].size == ACE6_CAPTURE_PERIOD_BYTES);
	reply[1] = (uint32_t)base;
	assert(ace6_capture_complete(slots, base, handle, 20, reply, sizeof(reply)) == ACE6_CAPTURE_COMPLETE);
	assert(slots[0].done);

	puts("AudioReach capture DMA completion tests passed");
	return 0;
}
