/* AudioReach read-shared-memory v2, following AudioReach's rd_sh_mem_ep_api.h. */
#ifndef ACE6_AUDIO_CAPTURE_H
#define ACE6_AUDIO_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define ACE6_CAPTURE_RATE           48000u
#define ACE6_CAPTURE_CHANNELS      2u
#define ACE6_CAPTURE_PERIOD_FRAMES 960u
#define ACE6_CAPTURE_FRAME_BYTES   (ACE6_CAPTURE_CHANNELS * sizeof(int16_t))
#define ACE6_CAPTURE_PERIOD_BYTES  (ACE6_CAPTURE_PERIOD_FRAMES * ACE6_CAPTURE_FRAME_BYTES)
#define ACE6_CAPTURE_SLOTS         4u
#define ACE6_CAPTURE_DMA_OFFSET    0x8000u
#define ACE6_CAPTURE_DMA_LIMIT     0xc000u
#define ACE6_CAPTURE_RD_BUFFER     0x0400100bu
#define ACE6_CAPTURE_RD_DONE       0x05001005u

/* HakiosAudio's codec_read() splits input into at most 4096 mono frames.
 * Before the first read the DSP may cross the watermark by one period,
 * then produce another callback's worth before the reader runs. */
#define ACE6_CAPTURE_READ_FRAMES 4096u
#define ACE6_CAPTURE_RING_FRAMES (2u * (ACE6_CAPTURE_READ_FRAMES + ACE6_CAPTURE_PERIOD_FRAMES))

static inline unsigned
ace6_capture_prime_frames(unsigned target)
{
	/* Keep a full DSP period in reserve after the first HAL read. */
	if (target < ACE6_CAPTURE_PERIOD_FRAMES) target = ACE6_CAPTURE_PERIOD_FRAMES;
	if (target > ACE6_CAPTURE_READ_FRAMES) target = ACE6_CAPTURE_READ_FRAMES;
	return target + ACE6_CAPTURE_PERIOD_FRAMES;
}

_Static_assert(ACE6_CAPTURE_DMA_OFFSET + ACE6_CAPTURE_SLOTS * ACE6_CAPTURE_PERIOD_BYTES <=
    ACE6_CAPTURE_DMA_LIMIT, "capture slots must not overlap the command buffer");
_Static_assert(ACE6_CAPTURE_PERIOD_BYTES % 64 == 0, "capture slots must not share cache lines");

struct ace6_capture_done {
	uint32_t status, addr_lo, addr_hi, handle, size;
	uint32_t timestamp_lo, timestamp_hi, flags, frames;
	uint32_t md_status, md_addr_lo, md_addr_hi, md_handle, md_size;
};

_Static_assert(sizeof(struct ace6_capture_done) == 56, "READ_BUF_DONE_V2 payload size");

struct ace6_capture_slot {
	uint32_t token;
	uint32_t size;
	bool done;
};

enum ace6_capture_completion {
	ACE6_CAPTURE_STALE,
	ACE6_CAPTURE_COMPLETE,
	ACE6_CAPTURE_INVALID,
};

/* The client serializes this with submission and clears a slot only after
 * the consumer has finished. Match the token before inspecting the payload
 * so a late or duplicate reply cannot release a newer use of the slot. */
static inline enum ace6_capture_completion
ace6_capture_complete(struct ace6_capture_slot slots[ACE6_CAPTURE_SLOTS],
    uint64_t capture_base, uint32_t handle, uint32_t token, const void *payload, uint32_t len)
{
	unsigned slot;
	if (token == 0) return ACE6_CAPTURE_STALE;
	for (slot = 0; slot < ACE6_CAPTURE_SLOTS; slot++) {
		if (slots[slot].token == token && !slots[slot].done) break;
	}
	if (slot == ACE6_CAPTURE_SLOTS) return ACE6_CAPTURE_STALE;

	struct ace6_capture_done reply;
	if (payload == NULL || len != sizeof(reply)) return ACE6_CAPTURE_INVALID;
	memcpy(&reply, payload, sizeof(reply));
	uint64_t address = (uint64_t)reply.addr_hi << 32 | reply.addr_lo;
	if (address != capture_base + slot * ACE6_CAPTURE_PERIOD_BYTES || reply.handle != handle ||
	    reply.status != 0 || reply.md_status != 0 || reply.md_size != 0 ||
	    reply.size > ACE6_CAPTURE_PERIOD_BYTES || (reply.size % ACE6_CAPTURE_FRAME_BYTES) != 0) {
		return ACE6_CAPTURE_INVALID;
	}

	slots[slot].size = reply.size;
	slots[slot].done = true;
	return ACE6_CAPTURE_COMPLETE;
}

#endif
