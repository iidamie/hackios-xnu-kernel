/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_QMP_H
#define ACE6_ADSP_QMP_H

#include <stdint.h>
#include <string.h>

enum {
 AQ_BASE = 0xc300000, AQ_BYTES = 0x400, AQ_HEADER = 0x3c, AQ_IPCC_SEND = 0x40600c,
 AQ_REMOTE_LINK = 0x0c, AQ_REMOTE_LINK_ACK = 0x10,
 AQ_REMOTE_CHANNEL = 0x14, AQ_REMOTE_CHANNEL_ACK = 0x18,
 AQ_REMOTE_SIZE = 0x1c, AQ_REMOTE_BOX = 0x20,
 AQ_LOCAL_LINK = 0x24, AQ_LOCAL_LINK_ACK = 0x28,
 AQ_LOCAL_CHANNEL = 0x2c, AQ_LOCAL_CHANNEL_ACK = 0x30,
 AQ_LOCAL_SIZE = 0x34, AQ_LOCAL_BOX = 0x38,
 AQ_UP = 0xffff, AQ_DOWN = 0xffff0000u,
 AQ_ADSP_FRAME = 0x64, /* OnePlus qcom_aoss.c: QMP_MSG_LEN */
};

struct aq_io {
 void *ctx;
 uint32_t (*read)(void *, uint64_t);
 void (*write)(void *, uint64_t, uint32_t);
 void (*delay)(void *, unsigned);
};

struct aq_state {
 unsigned code, link_owned, channel_owned, on_sent, off_sent, pending, closed;
 unsigned pending_load;
 uint32_t box, size, frame_bytes;
};

static inline uint32_t aq_read(const struct aq_io *io, uint32_t offset)
{
 return io->read(io->ctx, AQ_BASE + offset);
}

static inline void aq_write(const struct aq_io *io, uint32_t offset, uint32_t value)
{
 io->write(io->ctx, AQ_BASE + offset, value);
}

static inline void aq_ring(const struct aq_io *io)
{
 io->write(io->ctx, AQ_IPCC_SEND, 0);
}

static inline int aq_wait(const struct aq_io *io, uint32_t offset, uint32_t value)
{
 /* qcom_aoss uses a one-second ACK deadline. */
 for (unsigned i = 0; ; i++) {
  if (aq_read(io, offset) == value) return 1;
  if (i == 10000) return 0;
  io->delay(io->ctx, 100);
 }
}

/* AOP owns a posted frame until it clears the length, including after a timeout. */
static inline int aq_reap(const struct aq_io *io, struct aq_state *state)
{
 if (!state->pending) return 1;
 if (aq_read(io, state->box)) return 0;
 if (state->pending_load == 1) state->on_sent = 1;
 if (state->pending_load == 2) state->off_sent = 1;
 state->pending_load = state->pending = 0;
 if (state->code == 3) state->code = 0;
 return 1;
}

static inline int aq_close(const struct aq_io *io, struct aq_state *state)
{
 if (state->pending || ((state->channel_owned || state->link_owned) && aq_read(io, state->box))) return 0;
 if (state->channel_owned) {
  aq_write(io, AQ_LOCAL_CHANNEL, AQ_DOWN);
  aq_ring(io);
  if (!aq_wait(io, AQ_LOCAL_CHANNEL_ACK, AQ_DOWN)) return 0;
  state->channel_owned = 0;
 }
 if (state->link_owned) {
  aq_write(io, AQ_LOCAL_LINK, AQ_DOWN);
  aq_ring(io);
  if (!aq_wait(io, AQ_LOCAL_LINK_ACK, AQ_DOWN)) return 0;
  state->link_owned = 0;
 }
 state->closed = 1;
 return 1;
}

/* Caller holds the shared mailbox lock through each transaction. */
static inline int aq_open(const struct aq_io *io, struct aq_state *state, unsigned frame_bytes)
{
 memset(state, 0, sizeof(*state));
 state->code = 1;
 if (aq_read(io, 0) != 0x4d41494c || aq_read(io, 4) != 1 ||
     !frame_bytes || (frame_bytes & 3) || frame_bytes > AQ_BYTES - AQ_HEADER - 4) return 0;
 uint32_t box = aq_read(io, AQ_LOCAL_BOX), size = aq_read(io, AQ_LOCAL_SIZE);
 if (box < AQ_HEADER || (box & 3) || box >= AQ_BYTES ||
     size < frame_bytes + 4 || size > AQ_BYTES - box) return 0;
 uint32_t peer = aq_read(io, AQ_REMOTE_BOX), peer_size = aq_read(io, AQ_REMOTE_SIZE);
 if (peer_size && (peer < AQ_HEADER || (peer & 3) || peer >= AQ_BYTES ||
     peer_size > AQ_BYTES - peer || (peer < box + size && box < peer + peer_size))) return 0;
 state->box = box;
 state->size = size;
 state->frame_bytes = frame_bytes;
 state->code = 2;
 if (aq_read(io, box) || aq_read(io, AQ_REMOTE_LINK) != AQ_UP) return 0;
 uint32_t link = aq_read(io, AQ_LOCAL_LINK), channel = aq_read(io, AQ_LOCAL_CHANNEL);
 if ((link != 0 && link != AQ_UP && link != AQ_DOWN) ||
     (channel != 0 && channel != AQ_UP && channel != AQ_DOWN)) return 0;
 if (link != AQ_UP) {
  state->link_owned = 1;
  aq_write(io, AQ_REMOTE_LINK_ACK, AQ_UP);
  aq_write(io, AQ_LOCAL_LINK, AQ_UP);
  aq_ring(io);
 } else if (aq_read(io, AQ_REMOTE_LINK_ACK) != AQ_UP) {
  aq_write(io, AQ_REMOTE_LINK_ACK, AQ_UP);
  aq_ring(io);
 }
 if (!aq_wait(io, AQ_LOCAL_LINK_ACK, AQ_UP)) return 0;
 if (channel != AQ_UP) {
  state->channel_owned = 1;
  aq_write(io, AQ_LOCAL_CHANNEL, AQ_UP);
  aq_ring(io);
 }
 if (!aq_wait(io, AQ_REMOTE_CHANNEL, AQ_UP)) return 0;
 if (state->channel_owned || aq_read(io, AQ_REMOTE_CHANNEL_ACK) != AQ_UP) {
  aq_write(io, AQ_REMOTE_CHANNEL_ACK, AQ_UP);
  aq_ring(io);
 }
 if (!aq_wait(io, AQ_LOCAL_CHANNEL_ACK, AQ_UP)) return 0;
 state->code = 0;
 return 1;
}

static inline int aq_send_message(const struct aq_io *io, struct aq_state *state,
                                  const char *message, unsigned load)
{
 if (state->code || state->closed || state->pending || !state->frame_bytes ||
     aq_read(io, state->box) || aq_read(io, AQ_REMOTE_LINK) != AQ_UP || aq_read(io, AQ_LOCAL_LINK) != AQ_UP ||
     aq_read(io, AQ_REMOTE_CHANNEL) != AQ_UP || aq_read(io, AQ_LOCAL_CHANNEL) != AQ_UP ||
     aq_read(io, AQ_LOCAL_LINK_ACK) != AQ_UP ||
     aq_read(io, AQ_LOCAL_CHANNEL_ACK) != AQ_UP) return 0;
 size_t len = strlen(message);
 if (len >= state->frame_bytes) return 0;
 for (unsigned offset = 0; offset < state->frame_bytes; offset += 4) {
  uint32_t word = 0;
  for (unsigned i = 0; i < 4 && offset + i < len; i++)
   word |= (uint32_t)(uint8_t)message[offset + i] << (8 * i);
  aq_write(io, state->box + 4 + offset, word);
 }
 state->pending_load = load;
 state->pending = 1;
 aq_write(io, state->box, state->frame_bytes);
 (void)aq_read(io, state->box); /* Drain posted writes before ringing IPCC. */
 aq_ring(io);
 if (aq_wait(io, state->box, 0) && aq_reap(io, state)) return 1;
 state->code = 3;
 return 0;
}

static inline int aq_send_frame(const struct aq_io *io, struct aq_state *state, const char *message)
{
 return aq_send_message(io, state, message, 0);
}

static inline int aq_send(const struct aq_io *io, struct aq_state *state, unsigned on)
{
 if (on > 1) return 0;
 return aq_send_message(io, state, on ?
     "{class: image, res: load_state, name: adsp, val: on}" :
     "{class: image, res: load_state, name: adsp, val: off}", on ? 1 : 2);
}
#endif
