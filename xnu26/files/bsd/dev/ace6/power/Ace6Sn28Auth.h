/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SN28_AUTH_H
#define ACE6_SN28_AUTH_H

#include <stdbool.h>
#include <stdint.h>

enum { ACE6_SN28_AUTH_BYTES = 20, ACE6_SN28_AUTH_ITEM = 418 };

struct ace6_sn28_auth_slot {
    uint32_t result;
    uint8_t challenge[ACE6_SN28_AUTH_BYTES], expected[ACE6_SN28_AUTH_BYTES];
};

struct ace6_sn28_auth_io {
    void *context;
    bool (*write)(void *, uint8_t reg, const uint8_t *, unsigned count);
    bool (*read)(void *, uint8_t reg, uint8_t *, unsigned count);
    void (*wait_ms)(void *, unsigned);
};

static inline void
ace6_sn28_clear_auth(void *data, unsigned bytes)
{
    volatile uint8_t *out = data;
    for (unsigned i = 0; i < bytes; i++) out[i] = 0;
}

static inline bool
ace6_sn28_verify_slot(const struct ace6_sn28_auth_io *io, const struct ace6_sn28_auth_slot *slot)
{
    uint8_t challenge_bits = 0, expected_bits = 0, checksum = 0xff;
    const uint8_t block = 0;
    uint8_t reply[ACE6_SN28_AUTH_BYTES];
    for (unsigned i = 0; i < sizeof(reply); i++) {
        challenge_bits |= slot->challenge[i];
        expected_bits |= slot->expected[i];
        checksum -= slot->challenge[i];
    }
    if (!challenge_bits || !expected_bits ||
        !io->write(io->context, 0x3f, &block, 1) ||
        !io->write(io->context, 0x40, slot->challenge, sizeof(reply))) return false;
    io->wait_ms(io->context, 5);
    if (!io->write(io->context, 0x54, &checksum, 1)) return false;
    io->wait_ms(io->context, 10);
    bool read = io->read(io->context, 0x40, reply, sizeof(reply));
    uint8_t mismatch = 0;
    if (read) {
        for (unsigned i = 0; i < sizeof(reply); i++)
            mismatch |= reply[sizeof(reply) - 1 - i] ^ slot->expected[i];
    }
    ace6_sn28_clear_auth(reply, sizeof(reply));
    return read && mismatch == 0;
}

#endif
