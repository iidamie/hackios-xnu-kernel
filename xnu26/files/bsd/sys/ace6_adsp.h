/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_H
#define ACE6_ADSP_H

#include <stdbool.h>

/* Callbacks run on the ADSP worker. An enabled client may prepare resources
 * before firmware startup. start and poll run with GLINK available. A zero
 * poll interval ends that client. quiesce may complete bounded on-wire operations
 * during normal return. stop drains host I/O before DSP shutdown;
 * release follows a safe shutdown or unwinds prepare before firmware startup.
 * A failed start cleans up any app-level state before returning. */
struct ace6_adsp_client {
	bool (*enabled)(void);
	bool (*prepare)(void);
	bool (*start)(void);
	unsigned (*poll)(void);
	unsigned (*quiesce)(void);
	void (*stop)(void);
	bool (*release)(void);
};

extern const struct ace6_adsp_client ace6_adsp_audio_client;
extern const struct ace6_adsp_client ace6_adsp_motion_client;
extern const struct ace6_adsp_client ace6_adsp_battery_client;

void ace6_adsp_init(const struct ace6_adsp_client *const *clients, unsigned count);
void ace6_adsp_stop(void);
bool ace6_adsp_can_return(void);

#endif
