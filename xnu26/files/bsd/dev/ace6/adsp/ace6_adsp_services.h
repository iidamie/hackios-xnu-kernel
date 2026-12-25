/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_SERVICES_H
#define ACE6_ADSP_SERVICES_H

#include <stdbool.h>
#include <stdint.h>

typedef bool (*ace6_gpr_event_fn)(uint32_t src_port, uint32_t dst_port, uint32_t opcode,
    uint32_t token, const void *payload, uint32_t len);
typedef bool (*ace6_gpr_reply_fn)(uint32_t request, uint32_t response,
    const uint32_t *words, uint32_t word_count);

bool ace6_adsp_gpr_ready(void);
bool ace6_adsp_gpr_connected(void);
bool ace6_adsp_gpr_send(const void *packet, uint32_t length, uint32_t wait_ms,
    uint32_t *response, uint32_t *words, uint32_t capacity,
    ace6_gpr_reply_fn completes, ace6_gpr_reply_fn succeeded);
/* Removing a handler drains its callbacks. Callbacks must not send or change handlers. */
void ace6_adsp_gpr_set_event(uint32_t port, ace6_gpr_event_fn handler);

bool ace6_adsp_fastrpc_start(bool (*sensors_online)(void));
void ace6_adsp_fastrpc_stop(void);

#endif
