/* SPDX-License-Identifier: MIT */
#ifndef ACE6_SCREENSHOT_CHORD_H
#define ACE6_SCREENSHOT_CHORD_H

#include <stdbool.h>
#include <stdint.h>

/* Additional button ID in the /dev/hakios-touch records. */
#define ACE6_BUTTON_SNAPSHOT 5

enum {
    ACE6_KEY_POWER = 1u,
    ACE6_KEY_VOLUME_UP = 2u,
    ACE6_KEY_VOLUME_DOWN = 4u,
    ACE6_SCREENSHOT_FORM_MS = 120,
    ACE6_SCREENSHOT_HOLD_MS = 500,
};

enum ace6_chord_phase {
    ACE6_CHORD_IDLE, ACE6_CHORD_FORMING, ACE6_CHORD_PAIRED, ACE6_CHORD_PASSTHROUGH, ACE6_CHORD_CONSUMED,
};

struct ace6_screenshot_chord {
    enum ace6_chord_phase phase;
    unsigned pending, sent;
    uint64_t since_ms;
};

typedef void (*ace6_post_keys)(unsigned mask, int pressed);

static inline void
ace6_chord_send(struct ace6_screenshot_chord *chord, unsigned mask, ace6_post_keys post)
{
    post(chord->sent & ~mask, 0);
    post(mask & ~chord->sent, 1);
    chord->sent = mask;
}

static inline void
ace6_chord_cancel(struct ace6_screenshot_chord *chord, ace6_post_keys post)
{
    ace6_chord_send(chord, 0, post);
    *chord = (struct ace6_screenshot_chord){0};
}

/* Called for each debounced sample. A short chord becomes a single Snapshot
 * press, with neither constituent key sent. Pass singles and long holds to iOS. */
static inline bool
ace6_chord_update(struct ace6_screenshot_chord *chord, unsigned mask, uint64_t now_ms, ace6_post_keys post)
{
    switch (chord->phase) {
    case ACE6_CHORD_CONSUMED:
        if (mask == 0) chord->phase = ACE6_CHORD_IDLE;
        return false;
    case ACE6_CHORD_IDLE:
        if (mask == 0) return false;
        chord->phase = ACE6_CHORD_FORMING;
        chord->pending = mask;
        chord->since_ms = now_ms;
        /* A single poll may see both keys become stable. */
        /* fall through */
    case ACE6_CHORD_FORMING:
        if (now_ms - chord->since_ms <= ACE6_SCREENSHOT_FORM_MS &&
            (mask & chord->pending) == chord->pending &&
            (mask == (ACE6_KEY_POWER | ACE6_KEY_VOLUME_UP) ||
             mask == (ACE6_KEY_POWER | ACE6_KEY_VOLUME_DOWN))) {
            chord->phase = ACE6_CHORD_PAIRED;
            chord->pending = mask;
            chord->since_ms = now_ms;
            return false;
        }
        if (mask == chord->pending && (mask & (mask - 1)) == 0 &&
            now_ms - chord->since_ms < ACE6_SCREENSHOT_FORM_MS) {
            return false;
        }
        ace6_chord_send(chord, chord->pending, post);
        break;
    case ACE6_CHORD_PAIRED:
        if (!(mask & ~chord->pending) && now_ms - chord->since_ms < ACE6_SCREENSHOT_HOLD_MS) {
            if (mask == chord->pending) return false;
            chord->phase = mask ? ACE6_CHORD_CONSUMED : ACE6_CHORD_IDLE;
            return true;
        }
        ace6_chord_send(chord, chord->pending, post);
        break;
    case ACE6_CHORD_PASSTHROUGH:
        break;
    }
    ace6_chord_send(chord, mask, post);
    chord->phase = mask ? ACE6_CHORD_PASSTHROUGH : ACE6_CHORD_IDLE;
    return false;
}

#endif
